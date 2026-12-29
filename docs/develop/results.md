# Results in Python and C++

A script of yours can keep its run in a results file, `.pbr`, as the apps do. The file then has the signals with their units, the parameters and the script itself, opens in an app, and can be compared with other runs. This page shows how to write, read and change one. What a results file is good for stands in [[concepts/results|Results files]].

In Python the library is `paperboat.results`. Every Python session of Paperboat has it. For the `python3` of your computer, say where it is:

```sh
export PYTHONPATH=/usr/share/paperboat/runtimes/python/lib
```

## Write a run

The script `step.py` calculates how a motor starts at 1 V, and saves the speed:

```python
import paperboat.results as results

J, k, R = 0.0023, 0.042, 8.4   # inertia, torque constant, resistance
u, dt = 1.0, 0.1               # 1 V, a step of 0.1 s

t, w = [0.0], [0.0]
for i in range(1, 501):
    w.append(w[-1] + dt * k * (u - k * w[-1]) / (J * R))
    t.append(i * dt)

results.save("runs/step.pbr", {"t": t, "w": w},
             units={"w": "rad/s"}, title="Motor at 1 V")
```

The first list is the time, `t`. Every other list is a signal with that name.

![[motor-1v.csv]]

*The speed that `runs/step.pbr` holds. After 50 seconds the motor turns at 23.6 rad/s.*

In a terminal you see what the file has:

```text
$ paperboat pbr inspect runs/step.pbr
runs/step.pbr: Paperboat results (results 1.0, container 1.0), complete, zip, 6293 bytes
title: Motor at 1 V
created: 2026-12-24T22:25:28Z by script

PART             TYPE      ROLE   BYTES  HASH
tables/main.csv  text/csv  table  14099  ok
```

Double-click the file, and it opens in Julix, or in the first of your apps that shows results if you don't have Julix. A file that an app wrote opens in that app.

## Say more about the run

A month later you want to know which motor this was. `save` takes that as well:

```python
results.save("runs/step.pbr", {"t": t, "w": w},
             units={"w": "rad/s"}, title="Motor at 1 V",
             parameters=[{"kind": "parameter", "name": "J", "value": J, "unit": "kg.m2"},
                         {"kind": "parameter", "name": "u", "value": u, "unit": "V"}],
             events=[{"t": 10.9, "kind": "crossing", "name": "w > 15"}],
             sources=[{"path": "step.py", "text": open("step.py").read(), "role": "script"}])
```

| Argument | What it keeps |
| --- | --- |
| `title`, `description` | What the run is, in a few words |
| `units` | The unit of each signal |
| `parameters` | The values that the run was made with |
| `events` | What happened at one moment |
| `sources` | A copy of what made the run. Larger files are only listed, with their checksum |
| `log` | Messages, each with `level`, `source` and `text` |

Everything else goes into a *manifest*, a dictionary with the keys of the [specification](https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/results.md). Use one to describe a signal, to have several tables, or for a signal that is a vector:

```python
manifest = {"results": {
    "table":  [{"id": "main", "kind": "variable"}],
    "signal": [{"id": "w", "table": "main", "unit": "rad/s", "description": "Speed"},
               {"id": "pos", "table": "main", "unit": "m", "shape": [3]}],
}}
columns = {"t": [0.0], "w": [0.0], "pos[1]": [0.0], "pos[2]": [0.0], "pos[3]": [1.0]}
results.save("runs/arm.pbr", {"main": columns}, manifest)
```

- A signal holds numbers (`f64`), whole numbers (`i64`), `bool` or `text`. Without a word from you, the library takes the type from the values.
- `None` is a missing value.
- Copies of sources may have 8 MiB together. What is larger, or not plain text, is listed only.

## Keep passwords out

What looks like a key, a token or a password becomes `[removed]` in every text that you give, and a source that holds one is listed, not copied. The last line of the log says how many were removed. What is removed because of its name, such as the value of a parameter `mail_password`, is also taken out of the texts that you write later. Names stay as they are, such as that of a signal or an event.

A password of letters only or of digits only, or one with fewer than 8 characters, isn't followed in this way. No rule knows every secret, so keep them out yourself. A script that asks for its password, with `password = input()`, has no secret in it and is copied as usual.

## Write while it runs

A long run should not be lost if the script stops halfway. `ResultsWriter` writes row by row:

```python
writer = results.ResultsWriter("runs/live.pbr", {
    "title": "Motor at 1 V, as it runs",
    "results": {"table": [{"id": "main", "kind": "variable"}],
                "signal": [{"id": "w", "table": "main", "unit": "rad/s"}]}})
rows = writer.open_table("main", ["t", "w"])
for t, w in simulate():
    rows.append([t, w])
    rows.flush()
writer.close()
```

Until `close`, the rows are in the folder `runs/.live.pbr.writing`. If the script breaks off, the folder stays. It opens like a results file that ends at its last whole row:

```text
$ paperboat pbr inspect runs/.live.pbr.writing
runs/.live.pbr.writing: Paperboat results (results 1.0, container 1.0), stopped, folder, …
title: Motor at 1 V, as it runs
```

The next run refuses to start while that folder is there, so that nothing is overwritten. Keep it under another name or delete it.

`writer.log`, `writer.events` and `writer.parameters` take the same rows as the arguments of `save`, as often as you call them. Of a very long log, the first 10 000 and the last 1 000 lines are kept.

`paperboat pbr find` lists the run as *writing* while the script goes on, as *stopped* when it broke off, and as *complete* after `close`.

## Read a file

```python
r = results.load("runs/step.pbr")
w = r["w"]
print(w.unit, len(w), w.t[-1], round(w.value[-1], 2))
```

```text
rad/s 501 50.0 23.57
```

| You write | You get |
| --- | --- |
| `r["w"].t`, `.value`, `.unit` | A signal: times, values, unit |
| `r.columns("main")` | A table as a dictionary of lists |
| `r.title`, `r.parameters`, `r.events`, `r.log`, `r.sources` | What else was saved |
| `r.edits`, `r.edited` | The marks that later changes left, and whether one of them changed the data |
| `r.check()` | Whether each part is as it was written: `ok`, `wrong` or `unchecked` |
| `r.to_pandas("main")` | A DataFrame, if pandas is installed |

`load` reads everything at once. For a file that is too big for that, `results.open(path)` gives the rows one after the other, with `r.rows("main")`.

## Change a file

`rewrite` gives a file another title, description or view, and leaves everything else as it was, also parts that this library doesn't know:

```python
results.rewrite("runs/step.pbr", "runs/step.pbr", description="One volt from standstill.",
                note="for the report")
for e in results.load("runs/step.pbr").edits:
    print(e["at"], e["app"], e["summary"], e.get("note"))
```

```text
2026-12-25 08:08:06+00:00 script Changed description for the report
```

The change leaves a mark in the file. It says what was changed, when, by which app and by whom, and keeps what was there before. `note` is for your own words, and `app` names your program instead of `script`. An empty text removes the title or the description. If nothing changes, nothing is written.

`paperboat pbr edit runs/step.pbr --undo` takes the last change back.

## Read and write in C++

The package `paperboat-devel` has the library and its headers. It is on the [page of releases](https://github.com/paperboatlab/paperboat/releases), beside the installers. This program reads the file from above:

```cpp
#include <iostream>
#include <paperboat/pbr/results.hpp>

int main() {
  const auto run = paperboat::pbr::Results::open("runs/step.pbr");
  const auto w = run.series("w");
  std::cout << w.t.size() << " rows, " << std::get<double>(w.value.back()[0])
            << " rad/s after " << w.t.back() << " s\n";
}
```

```cmake
cmake_minimum_required(VERSION 3.25)
project(read CXX)
find_package(paperboat REQUIRED)
add_executable(read read.cpp)
target_link_libraries(read PRIVATE paperboat::pbr)
```

```text
501 rows, 23.5669 rad/s after 50 s
```

`ResultsWriter` writes in C++ as it does in Python. An app that runs beside `paperboatd` can take `ServiceWriter` in its place. It has the same calls, but Paperboat's service writes the file, and the other apps hear of the run while it goes on.

## Files of another kind

Results are one kind of *container*. Others, such as a sketch, are built in the same way: a zip of plain text with a manifest. `paperboat.pbr` opens any of them, and writes them too:

```python
from paperboat import pbr

with pbr.open("runs/step.pbr") as c:
    print(c.kind, list(c.parts))
    header, rows = c.csv("tables/main.csv")
```

```text
results ['events.csv', 'parameters.csv', 'sources/step.py', 'tables/main.csv']
```

## Write a library for another language

The [specification of the container](https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/container.md) and that of [results](https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/results.md) say all that a reader and a writer must do. In `docs/pbr/conformance` are files to test yours with: some to read, with the values that must come out, and some to write, byte for byte. Numbers are written in one way only, so the same run gives the same bytes in every language.

## See also

- **Topics:** [[guides/terminal/check-results|Work with results files]]
- **Concepts:** [[concepts/results|Results files]]
- **Reference:** [[reference/commands/results|Commands for results files]], [[reference/formats#pbr|File formats]]
- **For developers:** [[develop/building|Build from source]]
