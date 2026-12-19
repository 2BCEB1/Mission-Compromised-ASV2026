/* CAM_IF command function codes.
 * IMU-first scope has only NOOP (connectivity). The camera command layer
 * (e.g. SET_EXPOSURE / SET_GAIN for the sensor-destruction demo) would add
 * codes here later, mirroring ROT_IF's SET_ANGLE. */
#ifndef DEFAULT_CAM_IF_FCNCODE_VALUES_H
#define DEFAULT_CAM_IF_FCNCODE_VALUES_H

#define CAM_IF_CCVAL(x) CAM_IF_FunctionCode_##x

enum CAM_IF_FunctionCode_
{
    CAM_IF_FunctionCode_NOOP         = 0,
    CAM_IF_FunctionCode_SET_EXPOSURE = 1, /**< forwarded to CAM_ESP */
};

#endif
