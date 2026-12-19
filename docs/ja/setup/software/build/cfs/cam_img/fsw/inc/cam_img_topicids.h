/* CAM_IMG Application Topic IDs
 *   CMD 0x96 -> MID 0x1896 (APID 150) ; SEND_HK 0x97 -> MID 0x1897 (APID 151)
 *   HK_TLM 0x98 -> MID 0x0898 (APID 152)
 * In the gap between cam_if (0x93-0x95) and hk (0x9A-); free across the default
 * MISSION_GLOBAL_APPLIST. Re-verify against generated msgids (see verification doc).
 */
#ifndef CAM_IMG_TOPICIDS_H
#define CAM_IMG_TOPICIDS_H

#include "cam_img_topicid_values.h"

#define CAM_IMG_MISSION_CMD_TOPICID             CAM_IMG_MISSION_TIDVAL(CMD)
#define DEFAULT_CAM_IMG_MISSION_CMD_TOPICID     0x96
#define CAM_IMG_MISSION_SEND_HK_TOPICID         CAM_IMG_MISSION_TIDVAL(SEND_HK)
#define DEFAULT_CAM_IMG_MISSION_SEND_HK_TOPICID 0x97
#define CAM_IMG_MISSION_HK_TLM_TOPICID          CAM_IMG_MISSION_TIDVAL(HK_TLM)
#define DEFAULT_CAM_IMG_MISSION_HK_TLM_TOPICID  0x98

#endif
