idf_component_register(
    SRCS "imx219.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private_include"
    PRIV_REQUIRES esp_driver_gpio
    # keep the auto-detect entry (.esp_cam_sensor_detect_fn section) linked
    WHOLE_ARCHIVE
)
