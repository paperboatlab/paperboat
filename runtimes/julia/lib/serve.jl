# Entry point: julia --threads=1,1 serve.jl <socket> [session|station]  (the mode defaults to $PAPERBOAT_MODE)
#              julia serve.jl precompile  (what paperboatd runs to build the image below)
#
# lib/ is the PaperboatRuntime package (Project.toml, src/). Its precompiled image (with the workload in
# precompile.jl: a session's and a station's requests) lives in the first depot, the runtime's deps volume:
# loaded from there it starts with nothing to compile. When there is none that loads, the runtime runs from
# source and asks for one in the file $PAPERBOAT_PRECOMPILE names; paperboatd then has it built by a lease of
# its own, which outlives a short station (paperboat#661).
module PaperboatServe

const LIB = @__DIR__
const PKG = Base.PkgId(Base.UUID("8602d567-8f2c-598b-a56b-b3f42504237f"), "PaperboatRuntime")

# The package alone on the load path: the session's project must not decide what PaperboatRuntime is.
function with_lib_path(f)
    saved = copy(LOAD_PATH)
    copy!(LOAD_PATH, [LIB, "@stdlib"])
    try
        return f()
    finally
        copy!(LOAD_PATH, saved)
    end
end

# What an image must match to be loaded: this Julia, its flags and CPU, this source. paperboatd only compares it, to
# tell a build that was tried from a new one.
function wanted()
    crc = UInt32(0)
    for (dir, _, files) in walkdir(LIB), f in files
        crc = Base._crc32c(read(joinpath(dir, f)), Base._crc32c(f, crc))
    end
    flags = isdefined(Base, :CacheFlags) ? Base.CacheFlags() : ""
    target = unsafe_string(Base.JLOptions().cpu_target)
    "julia $VERSION $(Sys.BINDIR) $(Sys.CPU_NAME) $target $flags source $(string(crc; base = 16))"
end

# Ask paperboatd for an image, or (loaded) take back what an earlier runtime asked. Written whole: it is read at any time.
function ask(needed::Bool)
    request = get(ENV, "PAPERBOAT_PRECOMPILE", "")
    isempty(request) && return
    try
        needed || return ispath(request) && rm(request)
        tmp = "$request.$(getpid())"
        write(tmp, wanted())
        mv(tmp, request; force = true)
    catch  # a depot that can't be written, a full disk: from source, then
    end
    nothing
end

function load()
    isdefined(Base, :isprecompiled) || return Base.include(Main, joinpath(LIB, "PaperboatRuntime.jl"))  # Julia < 1.10
    cached = with_lib_path() do
        try
            Base.isprecompiled(PKG) ? Base.require(PKG) : nothing
        catch e
            println(stderr, "paperboat: the precompiled runtime did not load (", sprint(showerror, e), "); running from source")
            nothing
        end
    end
    ask(cached === nothing)
    cached === nothing || return cached
    Base.include(Main, joinpath(LIB, "PaperboatRuntime.jl"))
end

# --- the build ---

const ESRCH = 3

# Whether the process a pidfile names ("<pid> <host>") is known to be gone. A container's is another host: not known.
function gone(pidfile)
    words = isfile(pidfile) ? split(read(pidfile, String)) : []
    pid = length(words) == 2 && words[2] == gethostname() ? tryparse(Cint, words[1]) : nothing
    pid !== nothing && pid > 0 && ccall(:kill, Cint, (Cint, Cint), pid, 0) != 0 && Base.Libc.errno() == ESRCH
end

# What a build that was stopped left in the package's cache folder: its pidfile, which would hold this one up for 50 s,
# and the jl_… files it was writing. A live build touches its pidfile every 5 s, so one that stays as it is for longer
# is nobody's (its time is never compared with this clock: another machine's may have written it). While one is live,
# everything stays: Base waits for it.
function clear_leftovers(dir; watch = 12)
    entries() = isdir(dir) ? readdir(dir; join = true) : String[]
    held = Dict(f => mtime(f) for f in entries() if endswith(f, ".pidfile") && !gone(f))
    still = copy(held)
    t0 = time()
    while !isempty(still) && time() - t0 < watch
        sleep(0.5)
        filter!(((f, t),) -> ispath(f) && mtime(f) == t, still)
    end
    live = any(f -> ispath(f) && !haskey(still, f), keys(held))
    for f in entries()
        stale = endswith(f, ".pidfile") ? haskey(still, f) || !haskey(held, f) && gone(f) : !live && startswith(basename(f), "jl_")
        stale && rm(f; force = true, recursive = true)
    end
end

# Build the image as a runtime would load it, and load it: true when it came from the cache.
function precompile_image()
    with_lib_path() do
        if !Base.isprecompiled(PKG)
            clear_leftovers(joinpath(DEPOT_PATH[1], "compiled", "v$(VERSION.major).$(VERSION.minor)", PKG.name))
        end
        Base.require(PKG)
        origin = get(Base.pkgorigins, PKG, nothing)
        Base.isprecompiled(PKG; ignore_loaded = true) && origin !== nothing && origin.cachepath !== nothing
    end
end

end  # module PaperboatServe

if ARGS == ["precompile"]
    PaperboatServe.precompile_image() || (println(stderr, "the image that was built does not load"); exit(1))
else
    const PaperboatRuntime = PaperboatServe.load()
    PaperboatRuntime.serve(ARGS[1], length(ARGS) > 1 ? ARGS[2] : get(ENV, "PAPERBOAT_MODE", "session"))
end
