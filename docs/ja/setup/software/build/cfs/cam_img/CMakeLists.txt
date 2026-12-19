project(CFS_CAM_IMG C)

# CAM_IMG sources. cam_img_device.c is the transport-agnostic wire-protocol layer
# (shared with the standalone checkout); the app owns the OSAL socket I/O.
set(APP_SRC_FILES
  fsw/src/cam_img.c
  fsw/src/cam_img_cmds.c
  fsw/src/cam_img_dispatch.c
  fsw/shared/cam_img_device.c
)

# Create the app module
add_cfe_app(cam_img ${APP_SRC_FILES})

target_include_directories(cam_img PUBLIC fsw/inc fsw/shared)

# CAM_IMG issues CF_TxFileCmd on the SB, so it needs the cf app's public message
# interface (cf_msgids.h / cf_fcncodes.h / cf_msg.h / cf_extern_typedefs.h).
# cf exposes fsw/inc as PUBLIC; its config/ holds the default_cf_*.h these wrap.
# (cf's generated headers cf_platform_cfg.h / cf_msgid_values.h are already on
# the mission-wide generated include path.)
# Subscribe to ROT_IF housekeeping for the pointing angle, so
# rot_if's public message interface goes on the path the same way.
target_include_directories(cam_img PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../cf/fsw/inc
  ${CMAKE_CURRENT_SOURCE_DIR}/../cf/config
  ${CMAKE_CURRENT_SOURCE_DIR}/../rot_if/fsw/inc
  ${CMAKE_CURRENT_SOURCE_DIR}/../rot_if/config)

# NOTE: this skeleton targets the non-EDS build (native_std: CFE_EDS_ENABLED=OFF).
# CAM_IMG has no CFE table and no sample_lib dependency.
