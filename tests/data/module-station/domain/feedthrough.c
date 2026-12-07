/* The tank's y = x + d·u, in C that is not C++ (a variable named `new`): the module compiles a station's domain C files
   as C (#346), as a Modelica external function's C sources need. */
#include "domain/feedthrough.h"

double tank_feedthrough(double x, double d, double u) {
  double new = x + d * u;
  return new;
}
