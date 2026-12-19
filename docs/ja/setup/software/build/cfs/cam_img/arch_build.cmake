###########################################################
#
# CAM_IMG platform build setup
#
# This file is evaluated as part of the "prepare" stage
# and can be used to set up prerequisites for the build,
# such as generating header files
#
###########################################################

# The list of header files that control the CAM_IMG configuration
set(CAM_IMG_PLATFORM_CONFIG_FILE_LIST
  cam_img_internal_cfg_values.h
  cam_img_platform_cfg.h
  cam_img_perfids.h
  cam_img_msgids.h
  cam_img_msgid_values.h
)

generate_configfile_set(${CAM_IMG_PLATFORM_CONFIG_FILE_LIST})

