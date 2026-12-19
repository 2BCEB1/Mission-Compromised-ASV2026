project(CFS_ROT_IF C)

# ROT_IF sources. rot_device.c is the transport-agnostic wire-protocol layer
# (shared with the standalone checkout); the app owns the OSAL socket I/O.
set(APP_SRC_FILES
  fsw/src/rot_if.c
  fsw/src/rot_if_cmds.c
  fsw/src/rot_if_dispatch.c
  fsw/shared/rot_device.c
)

# Create the app module
add_cfe_app(rot_if ${APP_SRC_FILES})

target_include_directories(rot_if PUBLIC fsw/inc fsw/shared)

# NOTE: this skeleton targets the non-EDS build (native_std: CFE_EDS_ENABLED=OFF).
# ROT_IF has no CFE table and no sample_lib dependency.
