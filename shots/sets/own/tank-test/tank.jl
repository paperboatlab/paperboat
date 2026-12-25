using StepTools

t = 0:0.01:10
y = 5 .* (1 .- exp.(-t ./ 1.4))   # the level of a tank in cm, after a step

rise_time(t, y)
