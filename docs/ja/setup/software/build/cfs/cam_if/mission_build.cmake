###########################################################
# CAM_IF mission build setup
###########################################################
set(CAM_IF_MISSION_CONFIG_FILE_LIST
  cam_if_fcncode_values.h
  cam_if_interface_cfg_values.h
  cam_if_mission_cfg.h
  cam_if_perfids.h
  cam_if_msg.h
  cam_if_msgdefs.h
  cam_if_msgstruct.h
  cam_if_topicid_values.h
)

generate_configfile_set(${CAM_IF_MISSION_CONFIG_FILE_LIST})
