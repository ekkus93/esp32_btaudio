# mic_in — I2S slave receiver for the WROOM32's HFP microphone output, plus a
# pure tone meter (mic_meter, host-tested) that measures what arrives.
idf_component_register(SRCS "mic_meter.c" "mic_in.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_i2s)
