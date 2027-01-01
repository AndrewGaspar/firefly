# Only advertise controls supported by this game's Streamline and DLSS build.
set(DLSS_IDS "")
set(DLSS_OPTIONS "")
set(DLSS_INI "")
set(EXTRA_PRESETS "")
set(EXTRA_MULTIPLIERS "")
set(MODEL_APPLY restart)
if(MOD_ID STREQUAL "jackson")
  set(MODEL_APPLY live)
endif()
if(LATEST_DLSS)
  set(EXTRA_PRESETS [=[  { value = "12", label = "L" },
  { value = "13", label = "M" },
]=])
  set(EXTRA_MULTIPLIERS [=[  { value = "5", label = "5×" },
  { value = "6", label = "6×" },
]=])
endif()

macro(dlss_option key)
  set(fragment "${CMAKE_CURRENT_SOURCE_DIR}/packaging/${key}.toml.in")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${fragment}")
  file(READ "${fragment}" template)
  string(CONFIGURE "${template}" option_text @ONLY)
  string(APPEND DLSS_OPTIONS "${option_text}\n")
  string(APPEND DLSS_INI "${key}=0\n")
  string(APPEND DLSS_IDS ", \"dlss.${key}\"")
endmacro()

if(LATEST_DLSS OR MOD_ID STREQUAL "jackson")
  dlss_option(model)
endif()
if(MOD_ID STREQUAL "jackson")
  dlss_option(mfg)
endif()
