/* CAM_IMG command function codes.
 * CAPTURE and SET_INTERVAL move the imaging cadence under ground control. */
#ifndef DEFAULT_CAM_IMG_FCNCODE_VALUES_H
#define DEFAULT_CAM_IMG_FCNCODE_VALUES_H

#define CAM_IMG_CCVAL(x) CAM_IMG_FunctionCode_##x

enum CAM_IMG_FunctionCode_
{
    CAM_IMG_FunctionCode_NOOP         = 0,
    CAM_IMG_FunctionCode_CAPTURE      = 1, /**< take one image now */
    CAM_IMG_FunctionCode_SET_INTERVAL = 2, /**< autonomous imaging period (s), 0 = off */
};

#endif
