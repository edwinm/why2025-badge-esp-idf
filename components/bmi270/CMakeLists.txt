# Bosch BMI270 SensorAPI core (BSD-3-Clause, vendored from
# https://github.com/boschsensortec/BMI270_SensorAPI — interface glue lives
# in components/board_sensors).
idf_component_register(
    SRCS "bmi2.c" "bmi270.c"
    INCLUDE_DIRS "."
)
