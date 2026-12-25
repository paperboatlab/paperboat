# the package StepTools of tutorials/own-package.md, made and installed, and a folder with one script that uses it
. "$SHOTS_DIR/lib.sh"
reset
pretend julix=0.11.0 malachite=0.16.1 simplicial=0.14.2 articula=0.11.0
rm -rf "$HOME/work/step-tools" && mkdir -p "$HOME/work/step-tools" && cd "$HOME/work/step-tools"
cat > rise.jl <<'JL'
"The time a step response `y(t)` takes from 10 % to 90 % of its last value."
function rise_time(t, y)
    from = findfirst(>=(0.1 * y[end]), y)
    to = findfirst(>=(0.9 * y[end]), y)
    t[to] - t[from]
end
JL
paperboat package make step-tools rise.jl >/dev/null
paperboat package install --from ./step-tools >/dev/null
