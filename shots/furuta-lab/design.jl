# The gains of the speed controller, from the linear model of the motor
using JulixPlot, LinearAlgebra, TOML

include("out/ArmMotor-lin.jl")
A, B = linearized_model()[6:7]
a, b = A[1], B[1]            # the motor: dw/dt = a*w + b*u

ω, ζ = 5.0, 1.0              # how fast the loop is, in rad/s, and how well damped
kp = (2ζ * ω + a) / b
ki = ω^2 / b
println("kp = ", round(kp; digits = 3), ", ki = ", round(ki; digits = 3))

open("gains.toml", "w") do io
    TOML.print(io, Dict("kp" => kp, "ki" => ki))
end

# A step to 10 rad/s; the states of the loop are the speed and the integral of the error
M = [a-b*kp b*ki; -1 0]
N = [b * kp, 1]
ts = 0:0.01:4
controlled = [10 * (M \ ((exp(M * t) - I) * N))[1] for t in ts]
constant = [10 * (1 - exp(a * t)) for t in ts]
println("largest speed: ", round(maximum(controlled); digits = 1), " rad/s")

fig = Figure()
ax = Axis(fig[1, 1]; title = "Speed of the arm", xlabel = "t (s)", ylabel = "w (rad/s)")
lines!(ax, ts, constant; label = "constant voltage", color = :gray)
lines!(ax, ts, controlled; label = "with the controller")
axislegend(ax; position = :rb)
fig
