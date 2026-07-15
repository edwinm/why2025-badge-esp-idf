# Bosch BME690 (BME69x) SensorAPI core (BSD-3-Clause, vendored from
# https://github.com/boschsensortec/BME690_SensorAPI — interface glue lives
# in components/board_sensors).
idf_component_register(
    SRCS "bme69x.c"
    INCLUDE_DIRS "."
)
