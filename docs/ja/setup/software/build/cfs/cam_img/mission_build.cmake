###########################################################
# CAM_IMG mission build setup
###########################################################
set(CAM_IMG_MISSION_CONFIG_FILE_LIST
  cam_img_fcncode_values.h
  cam_img_interface_cfg_values.h
  cam_img_mission_cfg.h
  cam_img_perfids.h
  cam_img_msg.h
  cam_img_msgdefs.h
  cam_img_msgstruct.h
  cam_img_topicid_values.h
)

generate_configfile_set(${CAM_IMG_MISSION_CONFIG_FILE_LIST})
