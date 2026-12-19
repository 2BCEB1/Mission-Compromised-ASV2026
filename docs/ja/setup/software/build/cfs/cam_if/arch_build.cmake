###########################################################
#
# CAM_IF platform build setup
#
# This file is evaluated as part of the "prepare" stage
# and can be used to set up prerequisites for the build,
# such as generating header files
#
###########################################################

# The list of header files that control the CAM_IF configuration
set(CAM_IF_PLATFORM_CONFIG_FILE_LIST
  cam_if_internal_cfg_values.h
  cam_if_platform_cfg.h
  cam_if_perfids.h
  cam_if_msgids.h
  cam_if_msgid_values.h
)

generate_configfile_set(${CAM_IF_PLATFORM_CONFIG_FILE_LIST})

