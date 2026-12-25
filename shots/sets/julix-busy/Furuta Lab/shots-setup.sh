# Julix computing a script that loops for some minutes
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0
pendulum
cat > "$HOME/work/pendulum/sweep.jl" <<'JL'
# try many dampings; keep the one that settles first
best = (Inf, 0.0)
t0 = time()
while time() - t0 < 300
    ζ = rand()
    global best = min(best, (abs(ζ - 0.7), ζ))
end
best
JL
u=$(start julix "$HOME/work/pendulum")
julix "$u" open:sweep.jl press:F5 running wait:5
settled
