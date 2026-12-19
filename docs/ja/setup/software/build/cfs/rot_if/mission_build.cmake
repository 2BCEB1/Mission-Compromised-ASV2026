###########################################################
# ROT_IF mission build setup
###########################################################
set(ROT_IF_MISSION_CONFIG_FILE_LIST
  rot_if_fcncode_values.h
  rot_if_interface_cfg_values.h
  rot_if_mission_cfg.h
  rot_if_perfids.h
  rot_if_msg.h
  rot_if_msgdefs.h
  rot_if_msgstruct.h
  rot_if_topicid_values.h
)

generate_configfile_set(${ROT_IF_MISSION_CONFIG_FILE_LIST})
