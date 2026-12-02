set(include_dirs ".")

set(src_dirs ".")

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} PRIV_REQUIRES esp_timer)
