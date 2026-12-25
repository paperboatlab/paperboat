model ArmMotor "DC motor that turns the arm of a rotary pendulum"
  parameter Real R = 8.4 "Resistance of the winding in Ohm";
  parameter Real k = 0.042 "Torque in N.m per ampere";
  parameter Real J = 0.00023 "Inertia of arm and rotor in kg.m2";
  Modelica.Blocks.Interfaces.RealInput u "Voltage in V";
  Modelica.Blocks.Interfaces.RealOutput w(start = 0, fixed = true) "Speed of the arm in rad/s";
equation
  J * der(w) = k * (u - k * w) / R;
end ArmMotor;
