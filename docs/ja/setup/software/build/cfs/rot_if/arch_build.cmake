###########################################################
#
# ROT_IF platform build setup
#
# This file is evaluated as part of the "prepare" stage
# and can be used to set up prerequisites for the build,
# such as generating header files
#
###########################################################

# The list of header files that control the ROT_IF configuration
set(ROT_IF_PLATFORM_CONFIG_FILE_LIST
  rot_if_internal_cfg_values.h
  rot_if_platform_cfg.h
  rot_if_perfids.h
  rot_if_msgids.h
  rot_if_msgid_values.h
)

generate_configfile_set(${ROT_IF_PLATFORM_CONFIG_FILE_LIST})

