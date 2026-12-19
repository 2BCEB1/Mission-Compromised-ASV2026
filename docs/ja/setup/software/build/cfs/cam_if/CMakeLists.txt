project(CFS_CAM_IF C)

# CAM_IF sources. cam_device.c is the transport-agnostic wire-protocol layer
# (shared with the standalone checkout); the app owns the OSAL socket I/O.
set(APP_SRC_FILES
  fsw/src/cam_if.c
  fsw/src/cam_if_cmds.c
  fsw/src/cam_if_dispatch.c
  fsw/shared/cam_device.c
)

# Create the app module
add_cfe_app(cam_if ${APP_SRC_FILES})

target_include_directories(cam_if PUBLIC fsw/inc fsw/shared)

# NOTE: this skeleton targets the non-EDS build (native_std: CFE_EDS_ENABLED=OFF).
# CAM_IF has no CFE table and no sample_lib dependency.
