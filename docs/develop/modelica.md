# Modelica models and libraries

Articula edits Modelica `.mo` files through OpenModelica's `omc`, which runs as Paperboat's `omc` runtime. For writing and simulating models, see [Articula's guide](pb:articula/index). This page is about the runtime and its libraries.

## Libraries

Modelica libraries are packages of the `omc` runtime, of the kind `modelica-library`:

- `paperboat addon add modelica-library <name>` (or `paperboat package add omc <name>`) adds one for you, in every folder. Every session loads it with `loadModel(<name>)`.
- `paperboat package list omc` lists what you have.
- `paperboat addon remove` takes out the version that was added, never every installed version of the library.

Without a container, `omc` runs on your computer and uses your own `~/.openmodelica/libraries`, the folder OMEdit uses.

## From a model to other files

{kbd}`Ctrl E` in Articula writes a model out as a station, a linear station, its A, B, C, D matrices, or an FMU, among others ([From a model to a flow](../workflows/model-to-flow.md)).

## The omc runtime

Session mode only: the code of an `eval` is one `omc` expression, calls run one at a time, `interrupt` ends the session, and the working directory is `/` ([the runtime specification](https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md)).

## See also

- [Writing a package](packages.md)
- [From a model to a flow](../workflows/model-to-flow.md)
