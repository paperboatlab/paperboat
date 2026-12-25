model SpeedLoop "The motor with its speed controller"
  parameter Real kp = 0.1 "Volts for each rad/s that is missing";
  parameter Real ki = 0.1 "Volts for each rad/s that has been missing for a second";
  parameter Real r = 10 "Wanted speed in rad/s";
  ArmMotor motor;
  Real q(start = 0, fixed = true) "Integral of the error";
equation
  der(q) = r - motor.w;
  motor.u = kp * (r - motor.w) + ki * q;
end SpeedLoop;
