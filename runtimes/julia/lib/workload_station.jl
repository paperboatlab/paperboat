# The station the precompile workload loads and calls (precompile.jl): a block and a model.

struct Scale
    gain::Float64
end
Scale(; gain = 1.0) = Scale(gain)
step(b::Scale, ctx, inputs) = (PaperboatRuntime.log("workload"); Dict("y" => b.gain * get(inputs, "u", 0.0)))
fail(::Scale) = error("workload")

struct Mass
    k::Float64
    x0::Float64
end
Mass(; k = 1.0, x0 = 1.0) = Mass(k, x0)
initial(s::Mass) = [s.x0, 0.0]
derivatives(s::Mass, t, x, inputs) = [x[2], get(inputs, "f", 0.0) - s.k * x[1]]
read(s::Mass, x) = Dict("x" => x[1], "v" => x[2])
entities(s::Mass, id, z, x) = [Dict("id" => id * "/body", "shape" => "box", "pos" => [x[1], 0, z], "size" => [0.2, 0.2, 0.2])]

PaperboatRuntime.register("scale", Scale; definition = Dict(
    "label" => "Scale", "inputs" => ["u"], "outputs" => ["y"], "params" => [("gain", 1.0)]))
PaperboatRuntime.register("mass", Mass; definition = Dict(
    "base" => "model", "props" => [("k", 1.0), ("x0", 1.0)], "block" => Dict("inputs" => ["f"], "outputs" => ["x", "v"])))
