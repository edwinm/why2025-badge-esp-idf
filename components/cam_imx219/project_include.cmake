# Register the IMX219 ISP tuning JSON with esp_video's IPA, same mechanism
# as esp_cam_sensor's in-tree sensors.
if(CONFIG_CAMERA_IMX219)
    if(CONFIG_CAMERA_IMX219_DEFAULT_IPA_JSON_CONFIGURATION_FILE)
        idf_build_set_property(ESP_IPA_JSON_CONFIG_FILE_PATH "${COMPONENT_PATH}/cfg/imx219_default.json" APPEND)
    endif()
endif()
