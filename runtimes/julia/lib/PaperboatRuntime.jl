# paperboat-runtime/0 for Julia: a session (a live namespace) or a station (domain objects).
#
# Stdlib only (Sockets, Mmap, Base64, REPL), so it runs in the official Julia image with no network. It
# is a package (lib/Project.toml) that serve.jl loads precompiled when it can, from source otherwise.
# The spec is docs/runtime.md in the paperboat repository. Station files call
#
#     struct Gain; k::Float64; end
#     Gain(; k = 1.0) = Gain(k)
#     step(g::Gain, u) = g.k .* u
#     PaperboatRuntime.register("gain", Gain; definition = Dict("inputs" => ["u"], "outputs" => ["y"]))
#
# Session evals run on the root task, where SIGINT is sent (the daemon's `interrupt`). I/O tasks are
# @async on the same thread: Julia runs its event loop only on thread 1, so sockets are serviced
# whenever a cell yields, prints or ends. Station calls run on the default pool (--threads=2).
module PaperboatRuntime

using Sockets, Mmap, Base64
import REPL

export register

const PROTOCOL = "paperboat-runtime/0"

# --- JSON (just enough: objects, arrays, strings, numbers, booleans, null) ---

module JSON

function write_json(io::IO, x)
    if x === nothing || x === missing
        print(io, "null")
    elseif x isa Bool
        print(io, x ? "true" : "false")
    elseif x isa Integer
        print(io, x)
    elseif x isa AbstractFloat
        isfinite(x) ? print(io, Float64(x)) : print(io, "null")
    elseif x isa AbstractString || x isa Symbol
        write_string(io, string(x))
    elseif x isa AbstractDict
        print(io, '{')
        first = true
        for (k, v) in x
            first || print(io, ',')
            first = false
            write_string(io, string(k))
            print(io, ':')
            write_json(io, v)
        end
        print(io, '}')
    elseif x isa Union{AbstractArray,Tuple}
        print(io, '[')
        for (i, v) in enumerate(x)
            i > 1 && print(io, ',')
            write_json(io, v)
        end
        print(io, ']')
    elseif x isa NamedTuple
        write_json(io, Dict(string(k) => v for (k, v) in pairs(x)))
    else
        write_string(io, repr(x))
    end
end

function write_string(io::IO, s::String)
    print(io, '"')
    for c in s
        if c == '"'
            print(io, "\\\"")
        elseif c == '\\'
            print(io, "\\\\")
        elseif c == '\n'
            print(io, "\\n")
        elseif c == '\r'
            print(io, "\\r")
        elseif c == '\t'
            print(io, "\\t")
        elseif c < ' '
            print(io, "\\u", string(UInt16(c); base = 16, pad = 4))
        else
            print(io, c)
        end
    end
    print(io, '"')
end

json(x) = sprint(write_json, x)

mutable struct Parser
    s::String
    i::Int
end

function skipws(p::Parser)
    while p.i <= ncodeunits(p.s) && codeunit(p.s, p.i) in (0x20, 0x09, 0x0a, 0x0d)
        p.i += 1
    end
end

peekc(p::Parser) = p.i <= ncodeunits(p.s) ? Char(codeunit(p.s, p.i)) : '\0'

function expect(p::Parser, word::String)
    ncodeunits(p.s) >= p.i + ncodeunits(word) - 1 && p.s[p.i:p.i+ncodeunits(word)-1] == word || error("bad JSON at $(p.i)")
    p.i += ncodeunits(word)
end

function value(p::Parser)
    skipws(p)
    c = peekc(p)
    if c == '{'
        p.i += 1
        d = Dict{String,Any}()
        skipws(p)
        peekc(p) == '}' && (p.i += 1; return d)
        while true
            skipws(p)
            k = str(p)
            skipws(p)
            peekc(p) == ':' || error("bad JSON at $(p.i)")
            p.i += 1
            d[k] = value(p)
            skipws(p)
            c = peekc(p)
            p.i += 1
            c == '}' && return d
            c == ',' || error("bad JSON at $(p.i)")
        end
    elseif c == '['
        p.i += 1
        a = Any[]
        skipws(p)
        peekc(p) == ']' && (p.i += 1; return a)
        while true
            push!(a, value(p))
            skipws(p)
            c = peekc(p)
            p.i += 1
            c == ']' && return a
            c == ',' || error("bad JSON at $(p.i)")
        end
    elseif c == '"'
        return str(p)
    elseif c == 't'
        expect(p, "true"); return true
    elseif c == 'f'
        expect(p, "false"); return false
    elseif c == 'n'
        expect(p, "null"); return nothing
    else
        start = p.i
        while p.i <= ncodeunits(p.s) && peekc(p) in "+-0123456789.eE"
            p.i += 1
        end
        t = p.s[start:p.i-1]
        return something(tryparse(Int, t), parse(Float64, t))
    end
end

function str(p::Parser)
    peekc(p) == '"' || error("bad JSON string at $(p.i)")
    p.i += 1
    io = IOBuffer()
    while true
        b = codeunit(p.s, p.i)
        if b == UInt8('"')
            p.i += 1
            return String(take!(io))
        elseif b == UInt8('\\')
            e = Char(codeunit(p.s, p.i + 1))
            p.i += 2
            if e == 'u'
                u = parse(UInt16, p.s[p.i:p.i+3]; base = 16)
                p.i += 4
                if 0xd800 <= u < 0xdc00 && peekc(p) == '\\'  # a surrogate pair
                    lo = parse(UInt16, p.s[p.i+2:p.i+5]; base = 16)
                    p.i += 6
                    print(io, Char(0x10000 + ((UInt32(u) - 0xd800) << 10) + (lo - 0xdc00)))
                else
                    print(io, Char(u))
                end
            else
                print(io, e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : e)
            end
        else
            write(io, b)
            p.i += 1
        end
    end
end

parse_json(s::AbstractString) = value(Parser(String(s), 1))

end  # module JSON

# --- framing ---

mutable struct Connection
    io::IO
    lock::ReentrantLock
end

# SIGINT throws an InterruptException in whatever task thread 1 is in, at any safepoint. It is meant for
# the cell, which runs on the root task. Everywhere else (the I/O tasks, the root task between requests)
# it is deferred (`deferring`, Julia's own per-task deferral), so a request being read or a reply being
# written is never cut short (pb#114). It lands only in a wait (`uninterrupted`), where it is passed on
# to the cell (a waiting task woken with the exception). If the cell has not started yet, it stops the
# cell as the cell starts. With no request on its way, it is dropped.
const ROOT = Ref{Union{Task,Nothing}}(nothing)  # the root task in session mode; a station has no cell to stop
const SESSION = Ref{Any}(nothing)

const DEFERRED = :paperboat_sigint_deferred
"f() with SIGINT deferred in this task: it lands in the task's next `interruptible` region instead."
deferring(f) = disable_sigint(() -> task_local_storage(f, DEFERRED, true))
"f() where SIGINT can land, in a task that otherwise defers it."
interruptible(f) = get(task_local_storage(), DEFERRED, false) ? reenable_sigint(() -> task_local_storage(f, DEFERRED, false)) : f()

"The root task in a request's own code: an interrupt there is the request's."
in_request() = (s = SESSION[]; s !== nothing && current_task() === ROOT[] && s.in_code[])

function forward_interrupt()
    r, s = ROOT[], SESSION[]
    (r === nothing || s === nothing || istaskdone(r)) && return
    if s.in_code[]  # the request's own code, waiting (sleep, I/O): woken with it
        r === current_task() || schedule(r, InterruptException(); error = true)
    elseif s.running[] || isready(s.jobs)
        s.pending[] = true  # a request being set up or on its way: it stops as its code starts
    end
end

"The request's own code, on the root task: where an interrupt lands, and one held for it as it starts."
function request_code(f)
    s = SESSION[]
    s === nothing && return interruptible(f)
    interruptible() do
        s.in_code[] = true
        try
            s.pending[] && (s.pending[] = false; throw(InterruptException()))
            f()
        finally
            s.in_code[] = false
        end
    end
end

"""f(), again after an interrupt meant for the cell (forwarded to it): for a wait that consumed nothing."""
function uninterrupted(f)
    while true
        try
            return interruptible(f)
        catch e
            e isa InterruptException || rethrow()
            forward_interrupt()
        end
    end
end

"An I/O task: SIGINT lands only in its waits (`uninterrupted`)."
function io_task(f)
    @async begin
        started = Ref(false)
        while true
            try
                return deferring(() -> (started[] = true; f()))
            catch e
                e isa InterruptException || rethrow()  # one that came before it deferred them, or as f ended
                forward_interrupt()
                started[] && return
            end
        end
    end
end

function send(c::Connection, msg)
    data = Vector{UInt8}(JSON.json(msg))
    uninterrupted(() -> lock(c.lock))
    try
        write(c.io, htol(UInt32(length(data))), data)
        flush(c.io)
        return true
    catch e
        # an interrupt while the write completes: libuv still has the bytes, so it is sent; the cell's own stops it
        if e isa InterruptException
            in_request() && rethrow()
            forward_interrupt()
            return true
        end
        return false
    finally
        unlock(c.lock)
    end
end

# Only the waits can be interrupted: a message is read whole once its bytes are there.
function recv(c::Connection)
    try
        uninterrupted(() -> eof(c.io)) && return nothing
        uninterrupted(() -> Base.wait_readnb(c.io, 4))
        n = Int(ltoh(read(c.io, UInt32)))
        uninterrupted(() -> Base.wait_readnb(c.io, n))
        return JSON.parse_json(String(read(c.io, n)))
    catch
        return nothing
    end
end

# Where the runtime started (serve): the lease's work folder, writable in a read-only project (docs/control.md).
const WORK = Ref("")

# A write into a read-only project ($PAPERBOAT_READONLY, an example: pb#85) says so and what to do: where to write
# instead, the working directory, else (a cell that runs in a folder of the project, as Malachite's do: QA N5) the
# lease's work folder; never a folder of the project, read-only too.
function readonly_hint(e, message)
    project = get(ENV, "PAPERBOAT_PROJECT", "")
    (isempty(get(ENV, "PAPERBOAT_READONLY", "")) || isempty(project)) && return ""
    denied = (e isa SystemError && e.errnum in (Libc.EACCES, Libc.EPERM, Libc.EROFS)) ||
             (e isa Base.IOError && e.code in (Base.UV_EACCES, Base.UV_EPERM, Base.UV_EROFS))
    denied || return ""
    # the path the message names, as Python's filename: a relative one (after a `cd` into the project) is under pwd()
    root = rstrip(project, '/')
    within(p) = (a = rstrip(abspath(p), '/'); a == root || startswith(a, root * "/"))
    (occursin(root, message) || any(m -> within(m.captures[1]), eachmatch(r"\"([^\"]+)\"", message))) || return ""
    hint = " (the project $project is read-only: it is an example; copy it to change it"
    cwd = try pwd() catch; "" end
    !isempty(cwd) && !within(cwd) && return "$hint, or write under the working directory, $cwd)"
    !isempty(WORK[]) && !within(WORK[]) && return "$hint, or write under the lease's work folder, $(WORK[]))"
    "$hint)"
end

# a frame of this package's own code (its loop, run_eval, capturing, the debugger)
function ours(f::Base.StackTraces.StackFrame)
    m = parentmodule(f)
    while m isa Module
        m === (@__MODULE__) && return true
        m === parentmodule(m) && return false
        m = parentmodule(m)
    end
    false
end

# Glue between the user's frames and where the process started: this package, Base and Core (invokelatest,
# include_string, eval), serve.jl's top level, C; an inlined frame with no module (Core's eval) goes with its ip's others.
glue(f::Base.StackTraces.StackFrame) = f.from_c || ours(f) || f.func === Symbol("top-level scope") && basename(string(f.file)) == "serve.jl" ||
    (m = parentmodule(f); m === nothing ? f.inlined : Base.moduleroot(m) in (Base, Core))

# The trace without the runtime's outer frames (Python drops the same): every frame from the error out to the
# outermost user frame, the cell's top level or a station's method, stays, runtime calls between them too.
function user_backtrace(bt)
    k = length(bt)
    while k > 0 && all(glue, Base.StackTraces.lookup(bt[k]))
        k -= 1
    end
    bt[1:k]
end

function errdict(e, bt = catch_backtrace())
    e isa LoadError && return errdict(e.error, bt)
    message = Base.invokelatest(sprint, showerror, e)  # it names the station's functions, newer than the server loop's world
    Dict("type" => string(nameof(typeof(e))), "message" => message * readonly_hint(e, message),
         "traceback" => sprint(Base.show_backtrace, user_backtrace(bt)))
end

include(joinpath(@__DIR__, "Debugger.jl"))

# --- station registry ---

const TYPES = Dict{String,Tuple{Any,Dict{String,Any}}}()

"""register(name, constructor; definition): make `constructor` available to `new` as `name`."""
register(name::AbstractString, ctor; definition = Dict{String,Any}()) =
    (TYPES[String(name)] = (ctor, Dict{String,Any}(string(k) => v for (k, v) in definition)); nothing)

"""log(text; level = "info"): a line for the client (Simplicial's Console) from station code, while it answers a request."""
function log(text; level::AbstractString = "info")
    conn = get(task_local_storage(), :paperboat_conn, nothing)
    conn === nothing ? println(stderr, text) : send(conn, Dict("type" => "log", "level" => level, "text" => string(text)))
    nothing
end

# --- session ---

mutable struct Target
    conn::Union{Nothing,Connection}
    id::Any
end
const TARGET = Target(nothing, nothing)

struct PBDisplay <: AbstractDisplay end
Base.display(::PBDisplay, x) = TARGET.conn === nothing ? throw(MethodError(display, (x,))) :
    send(TARGET.conn, Dict("type" => "display", "id" => TARGET.id, "data" => mime(x)))

# A figure an app draws itself (docs/runtime.md "Figures"): JSON with its scene, from a plotting library
# (JulixPlot). Sent instead of the value's images: each of those costs a render, and the app exports on demand.
const FIGURE = MIME"application/vnd.paperboat.figure+json"()

function mime(@nospecialize(x))
    x === nothing && return nothing
    d = Dict{String,Any}("text/plain" => repr(MIME"text/plain"(), x; context = :limit => true))
    if showable(FIGURE, x)
        d[string(FIGURE)] = sprint(show, FIGURE, x)
        return d
    end
    for (m, key) in ((MIME"text/html"(), "text/html"), (MIME"image/svg+xml"(), "image/svg+xml"))
        showable(m, x) && (d[key] = repr(m, x))
    end
    showable(MIME"image/png"(), x) && (d["image/png"] = base64encode(io -> show(io, MIME"image/png"(), x)))
    return d
end

mutable struct Session
    mod::Module
    jobs::Channel{Any}
    running::Threads.Atomic{Bool}
    pending::Threads.Atomic{Bool}  # an interrupt for the request on its way, or being set up
    in_code::Threads.Atomic{Bool}  # the root task is in the request's own code (`request_code`)
    marker::String                 # holds the running request's number for the daemon, which interrupts it again if it goes on (pb#114)
    count::Int
    seen::Int                      # the last interrupt the daemon counted (`interrupting`) that `settle` saw
end

# Module() defines neither eval nor include (only `module` does): a cell's include resolves as a file's
# would, against the file including it (SOURCE_PATH), else the working folder (pb#92).
function newmodule()
    m = Module(:Session)
    Core.eval(m, quote
        eval(x) = Core.eval($m, x)
        include(path::AbstractString) = Base.include($m, path)
        include(mapexpr::Function, path::AbstractString) = Base.include(mapexpr, $m, path)
    end)
    m
end
Session(mod::Module, marker::String = "") = Session(mod, Channel{Any}(Inf), Threads.Atomic{Bool}(false), Threads.Atomic{Bool}(false), Threads.Atomic{Bool}(false), marker, 0, 0)

# The cell's output streams to the client while `f` runs; its displays go there too. Called deferring:
# only `f`, the cell's own code, can be interrupted. Julia drops an interrupt that lands in type inference,
# and the runtime's own code is inferred here on a first cell (from source: seconds); deferred, it waits for `f`.
function capturing(f, conn::Connection, id)
    TARGET.conn, TARGET.id = conn, id
    out = Pipe()
    saved_out, saved_err = stdout, stderr
    redirect_stdout(out)
    redirect_stderr(out)
    forward = io_task() do
        while !uninterrupted(() -> eof(out))
            text = String(readavailable(out))
            isempty(text) || send(conn, Dict("type" => "stream", "id" => id, "name" => "stdout", "text" => text))
        end
    end
    done = false
    try
        value = request_code(f)
        done = true
        return value
    finally
        Base.Libc.flush_cstdio()
        flush(stdout)
        redirect_stdout(saved_out)
        redirect_stderr(saved_err)
        close(out.in)
        # Julia throws a pending interrupt into a task as it starts, before its code runs: the output is sent from here
        lost = try
            wait(forward)
            false
        catch e
            e isa TaskFailedException && e.task.result isa InterruptException || rethrow()
            true
        end
        if lost
            text = read(out, String)
            isempty(text) || send(conn, Dict("type" => "stream", "id" => id, "name" => "stdout", "text" => text))
        end
        TARGET.conn, TARGET.id = nothing, nothing
        lost && done && throw(InterruptException())  # the interrupt it took was the cell's
    end
end

function run_eval(s::Session, code::String, cell::String, conn::Connection, id)
    capturing(conn, id) do
        value = Base.include_string(s.mod, code, cell)
        answer(s, code, value)
    end
end

function answer(s::Session, code::String, value)
    REPL.ends_with_semicolon(code) && (value = nothing)
    value === nothing || Core.eval(s.mod, :(ans = $(QuoteNode(value))))
    Dict("data" => Base.invokelatest(mime, value))  # the latest world: a cell may define the show it returns
end

# --- debugging (docs/runtime.md "Debugging") ---

describe(pairs) = (names = type_names(); [Dict{String,Any}("name" => string(k), "type" => type_name(names, typeof(v)),
                                                           "summary" => summary_of(v)) for (k, v) in pairs])
# a frame's locals; the top-level frame's are the session's variables
frame_locals(s::Session, f) = f === nothing ? Any[] : f.name == "top-level" ? variables(s) : describe(Debugger.frame_locals(f.id))

"A debug eval: the cell's statements instrumented, pausing at breakpoints and steps until told to go on."
function run_debug(s::Session, code::String, cell::String, conn::Connection, id, breakpoints)
    D = Debugger
    D.set_breakpoints!(cell, breakpoints)
    D.reset_session!(s.mod, cell;
        on_pause = (reason, file, line, frames) -> send(conn, Dict("type" => "debug", "id" => id, "event" => "stopped",
            "reason" => reason, "file" => file, "line" => line,
            "frames" => [Dict("id" => f.id, "name" => f.name, "line" => f.line) for f in reverse(frames)],
            "locals" => frame_locals(s, isempty(frames) ? nothing : frames[end]))),
        on_resume = () -> send(conn, Dict("type" => "debug", "id" => id, "event" => "resumed")))
    try
        capturing(conn, id) do
            answer(s, code, D.run_statements(s.mod, code, cell))
        end
    catch e
        (e isa D.DebugStopException || e isa LoadError && e.error isa D.DebugStopException) || rethrow()
        Dict("data" => nothing, "stopped" => true)
    finally
        D.finish_session!()
    end
end

"The `debug` op: answered by the reader at once, while a debug eval waits for it."
function debug_op(s::Session, args)
    D, cmd = Debugger, String(get(args, "command", ""))
    if cmd in ("continue", "over", "into", "out", "pause", "stop")
        D.STATE.active || return Dict("running" => false)
        D.request_command!(Symbol(cmd))
        return Dict("running" => true)
    elseif cmd == "breakpoints"
        D.set_breakpoints!(String(args["file"]), args["breakpoints"])
        return Dict()
    elseif cmd == "locals"
        D.STATE.paused || error("not paused")
        return Dict("locals" => frame_locals(s, D.frame(Int(args["frame"]))))
    elseif cmd == "eval"
        D.STATE.paused || error("not paused")
        f = D.frame(Int(args["frame"]))
        v = f === nothing || f.name == "top-level" ? Core.eval(s.mod, Meta.parse(String(args["code"]))) : D.eval_in_frame(f.id, String(args["code"]))
        return Dict("type" => type_name(type_names(), typeof(v)), "summary" => summary_of(v, 400))
    end
    error("debug command is continue, over, into, out, pause, stop, breakpoints, locals or eval")
end

# Problems in a piece of code, from Julia's own parser (JuliaSyntax, inside Base since 1.10): byte offsets
# like `complete`. Only parsing, no namespace: it answers at once, even while a cell runs.
function lint(code::String)
    JS = Base.JuliaSyntax
    ps = JS.ParseStream(code)
    JS.parse!(ps; rule = :all)
    problems = [Dict("from" => JS.first_byte(d) - 1, "to" => JS.last_byte(d),
                     "severity" => d.level == :error ? "error" : d.level == :warning ? "warning" : "info", "message" => d.message)
                for d in ps.diagnostics]
    Dict("problems" => problems)
end

# What a completion inserts. Julia 1.12 added `named_completion`, and its `\alpha` (a BslashCompletion) has no
# `completion_text` method any more, so 1.12+ ask the new way and 1.11 the old.
@static if isdefined(REPL.REPLCompletions, :named_completion)
    completion_text(c) = REPL.REPLCompletions.named_completion(c).completion
else
    completion_text(c) = REPL.REPLCompletions.completion_text(c)
end

# `pos` counts bytes (0-based, the cursor); REPLCompletions wants the index of the character before the cursor,
# which is `pos` only after an ASCII one: after `αβ` (4 bytes) it is 3.
function complete(s::Session, code::String, pos::Int)
    pos = clamp(pos, 0, ncodeunits(code))
    comps, range, _ = REPL.REPLCompletions.completions(code, prevind(code, pos + 1), s.mod)
    found = Dict{String,Any}()
    for c in comps
        get!(found, completion_text(c), c)
    end
    matches = sort!(collect(keys(found)))
    # in the latest world: a name the last cell made is there
    said = Base.invokelatest(() -> Tuple{String,String}[about(found[m], i <= DESCRIBED) for (i, m) in enumerate(matches)])
    Dict("matches" => matches, "kinds" => first.(said), "details" => last.(said), "start" => first(range) - 1, "end" => pos)
end

const DESCRIBED = 300  # how many names of a long list get their line; every one gets its kind

# What a match is: its kind ("function", "type", "module", "constant", "variable", "keyword", or "") and, when `line`, a
# line about it from its docstring or its type. It reads bindings, types and docstrings, and runs none of the person's
# code (no getproperty, no show). A name it can't read says nothing.
function about(c, line::Bool)
    try
        which = nameof(typeof(c))  # by name: the set of them differs between Julia's versions
        if which === :ModuleCompletion
            sym = Symbol(c.mod)
            isdefined(c.parent, sym) && !Base.isdeprecated(c.parent, sym) || return ("", "")
            v = getglobal(c.parent, sym)
            kind = v isa Module ? "module" : v isa Type ? "type" : v isa Function ? "function" :
                   isconst(c.parent, sym) ? "constant" : "variable"
            line || return (kind, "")
            kind in ("constant", "variable") && return (kind, type_name(type_names(), typeof(v)))
            doc = docline(Base.Docs.Binding(c.parent, sym))
            doc == "" && kind == "function" && (n = length(methods(v)); doc = n == 1 ? "1 method" : "$n methods")
            doc == "" && kind == "type" && (doc = declared(Base.unwrap_unionall(v)))
            return (kind, doc)
        elseif which === :KeywordCompletion
            text = get(Base.Docs.keywords, Symbol(c.keyword), nothing)
            return ("keyword", line && text !== nothing ? first_sentence(doctext(text)) : "")
        elseif which === :PackageCompletion
            return ("module", line ? "package" : "")
        elseif which === :MethodCompletion
            return ("function", "")
        elseif which === :FieldCompletion
            return ("variable", line ? fieldline(c.typ, c.field) : "")
        elseif which === :PropertyCompletion
            return ("variable", line ? fieldline(typeof(c.value), c.property) : "")
        elseif which === :BslashCompletion  # what `\name` turns into
            name = completion_text(c)
            return ("", line ? get(REPL.REPLCompletions.latex_symbols, name, get(REPL.REPLCompletions.emoji_symbols, name, "")) : "")
        end
    catch
    end
    ("", "")
end

fieldline(@nospecialize(T), name) =
    T isa DataType && name isa Symbol && hasfield(T, name) ? type_name(type_names(), fieldtype(T, name)) : ""

# A type without a docstring, as it is declared: "mutable struct <: AbstractVector{Int64}"
function declared(@nospecialize(T))
    T isa DataType || return ""
    what = isabstracttype(T) ? "abstract type" : isprimitivetype(T) ? "primitive type" : ismutabletype(T) ? "mutable struct" : "struct"
    supertype(T) === Any ? what : "$what <: $(type_name(type_names(), supertype(T)))"
end

# A docstring as it was written, with the values it interpolates (Int64's says "$(Sys.WORD_SIZE)-bit")
doctext(d::Base.Docs.DocStr) = join(t isa Union{AbstractString,Number,Symbol} ? string(t) : "" for t in d.text)

# The first sentence of a binding's docstring: its own module's first, then another's that documents it. From the raw
# text, as building the Markdown of hundreds of names would be slow.
function docline(b::Base.Docs.Binding)
    for m in Iterators.flatten(((b.mod,), Base.Docs.modules))
        docs = get(Base.Docs.meta(m), b, nothing)
        docs === nothing && continue
        for sig in docs.order
            line = first_sentence(doctext(docs.docs[sig]))
            line == "" || return line
        end
    end
    ""
end

# A docstring's ``math`` as text: \sqrt{x} is √x, \operatorname{sinc} is sinc
function plain_math(math::AbstractString)
    m = replace(strip(math, '`'), r"\\(?:operatorname|mathrm|mathbf|text)\{([^{}]*)\}" => s"\1")
    m = replace(m, r"\\[A-Za-z]+" => c -> get(REPL.REPLCompletions.latex_symbols, String(c), String(SubString(c, 2))))
    replace(m, r"[{}]" => "", "\\" => "")
end

# A docstring's first sentence, past the signature it starts with (indented or fenced), without Markdown's marks.
function first_sentence(doc::AbstractString)
    words, fenced = String[], false
    for raw in eachline(IOBuffer(doc))
        startswith(raw, "```") && (fenced = !fenced; isempty(words) ? continue : break)
        isempty(words) && (fenced || startswith(raw, "    ") || startswith(raw, '#')) && continue
        l = String(strip(raw))
        isempty(l) && (isempty(words) ? continue : break)
        push!(words, l)
        endswith(l, '.') && break
    end
    text = replace(join(words, ' '), r"\[`?([^\]`]*)`?\]\([^)]*\)" => s"\1", r"``[^`]*``" => plain_math)
    text = replace(text, r"\*\*|`" => "")
    m = match(r"^.*?(?<!e\.g)(?<!i\.e)(?<!vs)[.!?](?=\s|$)", text)
    m === nothing || (text = String(m.match))
    length(text) > 100 ? first(text, 99) * "…" : text
end

# A type's name is what `string` prints, which looks for aliases (`Vector{Float64}`) through the modules
# its parts come from: ~2 ms each with a big package loaded. Kept per type, until a package loads (its
# aliases can rename one).
const TYPE_NAMES = IdDict{Any,String}()
const TYPE_NAMES_MODULES = Ref(-1)

function type_names()
    n = length(Base.loaded_modules_array())
    if n != TYPE_NAMES_MODULES[] || length(TYPE_NAMES) > 10_000
        empty!(TYPE_NAMES)
        TYPE_NAMES_MODULES[] = n
    end
    TYPE_NAMES
end
type_name(names, @nospecialize(T)) = get!(() -> string(T), names, T)

# The first `n` characters of `repr(v; context = :limit => true)`, without printing the rest: show stops
# when they are written (a struct whose show ignores :limit could print for ever).
mutable struct Clip <: IO
    buf::IOBuffer
    chars::Int
    max::Int
end
struct ClipFull <: Exception end
function Base.write(io::Clip, b::UInt8)
    io.chars > io.max && throw(ClipFull())
    write(io.buf, b)
    (b & 0xc0) == 0x80 || (io.chars += 1)  # a character starts with any byte but a continuation byte
    return 1
end
function Base.unsafe_write(io::Clip, p::Ptr{UInt8}, n::UInt)
    for i in 1:n
        write(io, unsafe_load(p, i))
    end
    return Int(n)
end
Base.isopen(::Clip) = true

function summary_of(@nospecialize(v), n::Int = 120)
    io = Clip(IOBuffer(), 0, n)
    try
        show(IOContext(io, :limit => true), v)
    catch e
        e isa ClipFull || rethrow()
    end
    first(String(take!(io.buf)), n)
end

# Bounded for a module of any size: the first MAX_VARIABLES values, by name.
const MAX_VARIABLES = 5000

function variables(s::Session)
    out = Any[]
    types = type_names()
    for n in names(s.mod; all = true)
        length(out) >= MAX_VARIABLES && break
        name = string(n)
        (startswith(name, '#') || n in (:eval, :include, :Session, :ans)) && continue
        isdefined(s.mod, n) || continue
        v = getfield(s.mod, n)
        (v isa Module || v isa Function || v isa Type) && continue
        item = Dict{String,Any}("name" => name, "type" => type_name(types, typeof(v)), "summary" => summary_of(v))
        applicable(length, v) && !(v isa AbstractString) && try item["size"] = length(v) catch end
        push!(out, item)
    end
    out
end

function interrupt(s::Session)
    s.running[] || return false
    ccall(:kill, Cint, (Cint, Cint), getpid(), 2)  # SIGINT: an InterruptException, passed on to the root task
    return true
end

"The running request's number in the marker (\"\": none), replaced whole: the daemon reads it at any time."
function mark(s::Session, text::String)
    isempty(s.marker) && return
    try
        isempty(text) ? rm(s.marker; force = true) : (write(s.marker * ".tmp", text); mv(s.marker * ".tmp", s.marker; force = true))
    catch
    end
end

# The daemon sends each interrupt with `interrupting` saying "sending N" (written before it reads `cell`) and
# then "sent N", N counting its signals. A request writes `cell` first and reads `interrupting` after, so either
# the daemon sees this request's number (and sends nothing again), or this request sees the signal coming: it
# waits for it, however long the kill takes, and drops it, as it was never this one's. By N and this runtime's own
# clock, never the file's time: the daemon's clock can be another machine's (podman machine on macOS).
const KILL_TIME = 25  # s: the daemon gives `podman kill` 20; a "sending" for longer is a daemon that died

function settle(s::Session)
    isempty(s.marker) && return
    interrupting = joinpath(dirname(s.marker), "interrupting")
    function said()
        w = try split(read(interrupting, String)) catch; String[] end
        n = length(w) == 2 ? tryparse(Int, w[2]) : nothing
        n === nothing ? ("", 0) : (String(w[1]), n)
    end
    what, n = said()
    n > s.seen || return  # none since the last one this runtime dropped or took
    t0 = time_ns()
    while what == "sending" && time_ns() - t0 < KILL_TIME * 10^9
        sleep(0.01)
        what, n = said()
    end
    s.seen = n
    sleep(0.1)  # its last hop: podman's init passes it on
    try
        reenable_sigint(() -> nothing)  # one that came lands here
    catch e
        e isa InterruptException || rethrow()
    end
    s.pending[] = false  # and one an I/O task took for a request on its way
end

# An eval's interrupt comes wrapped in a LoadError, one per include deep: its traceback, symbolized through the
# scheduler's C frames, took seconds, and a client restarts a session that doesn't answer soon (pb#236)
interrupt_of(e) = e isa LoadError ? interrupt_of(e.error) : e isa InterruptException

# Called deferring: an interrupt lands only in the wait for the next request and in the request's own code.
function main_loop(s::Session)
    while true
        job = uninterrupted(() -> take!(s.jobs))
        job === nothing && return
        conn, id, f = job
        s.count += 1
        mark(s, string(s.count))
        settle(s)
        s.running[] = true
        outcome = try
            s.pending[] && (s.pending[] = false; throw(InterruptException()))  # it came while this was on its way
            (true, Base.invokelatest(f), nothing)  # interruptible where it says so
        catch e
            (false, e, catch_backtrace())
        finally
            s.running[] = false
            s.pending[] = false  # it came as the request ended: for none
            mark(s, "")  # at once, not after the reply is made: the daemon interrupts again while it is there
        end
        ok, value, bt = outcome
        reply = ok ? Dict("id" => id, "ok" => true, "result" => value) :
                interrupt_of(value) ?
                Dict("id" => id, "ok" => false, "error" => Dict("type" => "InterruptException", "message" => "interrupted", "traceback" => "")) :
                Dict("id" => id, "ok" => false, "error" => errdict(value, bt))
        send(conn, reply)
    end
end

# --- station ---

mutable struct Station
    conn::Connection
    mod::Module
    instances::Dict{Int,Any}
    bound::Dict{Int,Tuple{Any,Any}}
    next::Int
    channel::Any
    folder::String  # the station's own, once loaded
end

Station(conn, mod::Module = Module(:Station)) = Station(conn, mod, Dict{Int,Any}(), Dict{Int,Tuple{Any,Any}}(), 0, nothing, "")

# `include` in a station's code, as in a script: a path beside the file that calls it (in a method that runs later,
# beside the station's file), and never outside the station's folder.
function station_include(mod::Module, file::String, folder::String, mapexpr::Function, path::AbstractString)
    full = normpath(joinpath(dirname(Base.source_path(file)), path))
    real, root = ispath(full) ? (realpath(full), realpath(folder)) : (full, folder)  # a link may lead outside too
    startswith(real, joinpath(root, "")) || error("include(\"$path\") leaves the station's folder, $folder")
    Base.include(mapexpr, mod, full)
end

function load!(st::Station, path::String)
    project = get(ENV, "PAPERBOAT_PROJECT", pwd())
    full = normpath(isabspath(path) ? path : joinpath(project, path))
    st.folder = startswith(full, joinpath(normpath(project), "")) ? normpath(project) : dirname(full)
    Core.eval(st.mod, :(const PaperboatRuntime = $(@__MODULE__)))
    # a `module` (the precompile workload's) has its own include; a station's bare Module has none
    isdefined(st.mod, :include) || Core.eval(st.mod, quote
        include(path::AbstractString) = $station_include($(st.mod), $full, $(st.folder), identity, path)
        include(mapexpr::Function, path::AbstractString) = $station_include($(st.mod), $full, $(st.folder), mapexpr, path)
    end)
    Base.include(st.mod, full)
    Dict("types" => [Dict("name" => n, "definition" => d) for (n, (_, d)) in TYPES])
end

function new!(st::Station, type::String, params)
    haskey(TYPES, type) || error("no station type \"$type\" (registered: $(join(sort!(collect(keys(TYPES))), ", ")))")
    ctor = TYPES[type][1]
    kw = (Symbol(k) => v for (k, v) in (params === nothing ? Dict() : params))
    st.next += 1
    st.instances[st.next] = Base.invokelatest(ctor; kw...)
    Dict("instance" => st.next)
end

# the latest world: since Julia 1.12 bindings have world ages, and a station defines its methods after
# the server loop started (a plain getfield there would still see Base.step, not the station's step)
methodof(obj, name) = Base.invokelatest(getglobal, parentmodule(typeof(obj)), Symbol(name))

call!(st::Station, instance::Int, method::String, args) =
    Base.invokelatest(methodof(st.instances[instance], method), st.instances[instance], (args === nothing ? () : args)...)

function bind!(st::Station, instance::Int, method::String)
    obj = st.instances[instance]
    st.next += 1
    st.bound[st.next] = (obj, methodof(obj, method))
    Dict("handle" => st.next)
end

# A fast call's error carries no traceback: its type and the person's line are in its words, as Python says them.
function fast_message(e, bt, folder::String)
    error = errdict(e, bt)
    type, text = error["type"], error["message"]
    startswith(text, type) || (text = "$type: $text")
    for ip in bt, f in Base.StackTraces.lookup(ip)  # innermost first
        file = string(f.file)
        startswith(file, joinpath(folder, "")) || continue
        first, rest... = split(text, '\n'; limit = 2)
        return join(["$first ($(relpath(file, folder)), line $(f.line))"; rest], '\n')
    end
    text
end

const SYS_futex = Sys.ARCH === :aarch64 ? 98 : 202
struct Timespec
    sec::Clong
    nsec::Clong
end
futex_wait(p::Ptr{UInt32}, v::UInt32) =
    (ts = Ref(Timespec(0, 50_000_000));
     ccall(:syscall, Clong, (Clong, Ptr{UInt32}, Cint, UInt32, Ref{Timespec}, Ptr{Cvoid}, Cint), SYS_futex, p, 0, v, ts, C_NULL, 0))
futex_wake(p::Ptr{UInt32}) =
    ccall(:syscall, Clong, (Clong, Ptr{UInt32}, Cint, UInt32, Ptr{Cvoid}, Ptr{Cvoid}, Cint), SYS_futex, p, 1, UInt32(1), C_NULL, C_NULL, 0)
load_acq(p::Ptr{UInt32}) = Core.Intrinsics.atomic_pointerref(p, :acquire)
store_rel(p::Ptr{UInt32}, v::UInt32) = Core.Intrinsics.atomic_pointerset(p, v, :release)

function shm!(st::Station, path::String, capacity::Int)
    st.channel === nothing || error("this connection already has a shared-memory channel")
    full = isabspath(path) ? path : joinpath(get(ENV, "PAPERBOAT_IPC", pwd()), path)
    slot = (64 + 8capacity + 63) ÷ 64 * 64
    mem = open(io -> Mmap.mmap(io, Vector{UInt8}, 2slot), full, "r+")
    st.channel = mem
    # the seq as `shm` finds it, not as the loop does once it runs: the client's first call may come before (pb#79)
    seen = GC.@preserve mem load_acq(Ptr{UInt32}(pointer(mem)))
    Threads.@spawn :default fast_loop(st, mem, slot, capacity, seen)
    Dict{String,Any}()
end

function fast_loop(st::Station, mem::Vector{UInt8}, slot::Int, capacity::Int, seen::UInt32)
    GC.@preserve mem begin
        base = pointer(mem)
        req_seq, rep_seq = Ptr{UInt32}(base), Ptr{UInt32}(base + slot)
        req_handle, req_n = Ptr{UInt32}(base + 4), Ptr{UInt32}(base + 8)
        rep_status, rep_n = Ptr{UInt32}(base + slot + 4), Ptr{UInt32}(base + slot + 8)
        req_vals = unsafe_wrap(Array, Ptr{Float64}(base + 64), capacity)
        rep_vals = unsafe_wrap(Array, Ptr{Float64}(base + slot + 64), capacity)
        while true
            spins = 0
            while (now = load_acq(req_seq)) == seen
                spins += 1
                if spins > 200
                    futex_wait(req_seq, seen)
                    yield()  # other connections' channels share this thread
                end
            end
            seen = now
            seen == typemax(UInt32) && return
            handle = Int(unsafe_load(req_handle))
            n = Int(unsafe_load(req_n))
            try
                obj, f = st.bound[handle]
                out = Base.invokelatest(f, obj, req_vals[1:n])
                length(out) <= capacity || error("$(length(out)) outputs exceed the channel's capacity $capacity")
                for i in eachindex(out)
                    rep_vals[i] = Float64(out[i])
                end
                unsafe_store!(rep_n, UInt32(length(out)))
                unsafe_store!(rep_status, UInt32(0))
            catch e
                unsafe_store!(rep_n, UInt32(0))
                unsafe_store!(rep_status, UInt32(1))
                send(st.conn, Dict("type" => "fast_error", "handle" => handle,
                                   "message" => fast_message(e, catch_backtrace(), st.folder)))
            end
            store_rel(rep_seq, seen)
            futex_wake(rep_seq)
        end
    end
end

# a station request: on the default pool, with its connection for log()
onstation(f, conn) = fetch(Threads.@spawn :default task_local_storage(f, :paperboat_conn, conn))

# --- server ---

# The transports a client may use: those PAPERBOAT_TRANSPORTS names ("uds" when paperboatd relays the socket from a VM,
# where no shared memory crosses, paperboat#1), else all of them.
function transports()
    given = filter(!isempty, strip.(split(get(ENV, "PAPERBOAT_TRANSPORTS", ""), ",")))
    return [t for t in ["shm", "uds"] if isempty(given) || t in given]
end

hello(mode) = Dict(
    "type" => "hello", "protocol" => PROTOCOL, "mode" => mode,
    "runtime" => Dict("name" => "julia", "version" => string(VERSION)),
    "pid" => getpid(), "transports" => transports(),
    "ops" => vcat(["ping", "interrupt", "shutdown"],
                  vcat(["lint"], mode == "session" ? ["eval", "complete", "variables", "reset"] : ["load", "new", "call", "drop", "shm", "bind"])),
)

function serve_connection(io, mode::String, session, stop::Threads.Event, mod::Union{Module,Nothing} = nothing)
    conn = Connection(io, ReentrantLock())
    station = mode != "station" ? nothing : mod === nothing ? Station(conn) : Station(conn, mod)
    send(conn, hello(mode))
    while true
        msg = recv(conn)
        msg === nothing && break
        id, op = get(msg, "id", nothing), get(msg, "op", "")
        args = something(get(msg, "args", nothing), Dict{String,Any}())
        ok(r) = send(conn, Dict("id" => id, "ok" => true, "result" => r))
        fail(e, bt) = send(conn, Dict("id" => id, "ok" => false, "error" => errdict(e, bt)))
        try
            if op == "ping"
                ok(Dict())
            elseif op == "interrupt"
                ok(Dict("interrupted" => session === nothing ? false : interrupt(session)))
            elseif op == "shutdown"
                ok(Dict())
                notify(stop)
                session === nothing || put!(session.jobs, nothing)
                break
            elseif op == "lint"
                ok(lint(String(args["code"])))
            elseif session !== nothing && op == "eval"
                code, cell = String(args["code"]), String(get(args, "cell", "cell"))
                if get(args, "debug", false) === true
                    bps = something(get(args, "breakpoints", nothing), Any[])
                    put!(session.jobs, (conn, id, () -> run_debug(session, code, cell, conn, id, bps)))
                else
                    put!(session.jobs, (conn, id, () -> run_eval(session, code, cell, conn, id)))
                end
            elseif session !== nothing && op == "debug"
                ok(debug_op(session, args))
            elseif session !== nothing && op == "complete"
                code, pos = String(args["code"]), Int(args["pos"])
                put!(session.jobs, (conn, id, () -> request_code(() -> complete(session, code, pos))))
            elseif session !== nothing && op == "variables"
                put!(session.jobs, (conn, id, () -> request_code(() -> variables(session))))
            elseif session !== nothing && op == "reset"
                put!(session.jobs, (conn, id, () -> (session.mod = newmodule(); Dict())))
            elseif station !== nothing && op == "load"
                ok(onstation(() -> load!(station, String(args["path"])), conn))
            elseif station !== nothing && op == "new"
                ok(onstation(() -> new!(station, String(args["type"]), get(args, "params", nothing)), conn))
            elseif station !== nothing && op == "call"
                ok(onstation(() -> call!(station, Int(args["instance"]), String(args["method"]), get(args, "args", nothing)), conn))
            elseif station !== nothing && op == "drop"
                obj = pop!(station.instances, Int(args["instance"]), nothing)
                filter!(kv -> kv[2][1] !== obj, station.bound)
                ok(Dict())
            elseif station !== nothing && op == "shm"
                ok(shm!(station, String(args["path"]), Int(args["capacity"])))
            elseif station !== nothing && op == "bind"
                ok(bind!(station, Int(args["instance"]), String(args["method"])))
            else
                send(conn, Dict("id" => id, "ok" => false, "error" => Dict("type" => "UnknownOp", "message" => "no op \"$op\" in $mode mode", "traceback" => "")))
            end
        catch e
            # a station's request runs in a task of its own: that task's trace says where in the person's code
            fail((e isa TaskFailedException ? last(current_exceptions(e.task)) : (e, catch_backtrace()))...)
        end
    end
    close(io)
end

"""serve(path, mode): listen on `path` and serve until a client sends `shutdown`. `mod`: the session's
or the station's namespace instead of a new one (the precompile workload's, which must be the package's own)."""
function serve(path::String, mode::String; mod::Union{Module,Nothing} = nothing)
    Base.exit_on_sigint(false)
    WORK[] = pwd()
    ispath(path) && rm(path)
    tmp = path * ".tmp"
    ispath(tmp) && rm(tmp)
    server = listen(tmp)
    mv(tmp, path; force = true)  # appears only when it can be connected to
    stop = Threads.Event()
    session = mode == "session" ? Session(mod === nothing ? newmodule() : mod, joinpath(dirname(path), "cell")) : nothing
    if session !== nothing
        pushdisplay(PBDisplay())
        # the project's environment, as `julia --project`: a folder's own Project.toml loads first with `using`
        project = get(ENV, "PAPERBOAT_PROJECT", "")
        isempty(project) || (Base.ACTIVE_PROJECT[] = project)
    end
    io_task() do
        while !stop.set
            sock = try
                uninterrupted(() -> accept(server))
            catch
                break
            end
            io_task(() -> serve_connection(sock, mode, session, stop, mod))
        end
    end
    if session !== nothing
        ROOT[] = current_task()
        SESSION[] = session
        # serve.jl's, else a cell's relative include resolves in lib/; a client may set its own for later evals (Julix)
        delete!(task_local_storage(), :SOURCE_PATH)
        deferring(() -> main_loop(session))  # the root task: where the cell's interrupt is sent
    else
        uninterrupted(() -> wait(stop))  # a station has no cell: an interrupt is dropped
    end
    close(server)
    ispath(path) && rm(path)
end

include(joinpath(@__DIR__, "precompile.jl"))

end  # module PaperboatRuntime
