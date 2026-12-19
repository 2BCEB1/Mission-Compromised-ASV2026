/* CAM_IF Application Topic IDs
 * MID derivation (mainline nasa/cFS @ d74cc5e):
 *   CMD MID = 0x1800 | topic ; TLM MID = 0x0800 | topic ; APID = MID & 0x7FF
 *   CMD 0x93 -> MID 0x1893 (APID 147) ; SEND_HK 0x94 -> MID 0x1894 (APID 148)
 *   HK_TLM 0x95 -> MID 0x0895 (APID 149)
 *
 * Chosen to be FREE across the entire default MISSION_GLOBAL_APPLIST, not just
 * the lab apps. The default sample_defs builds mm (0x87-0x89) and fm (0x8A-0x8E)
 * as well, which occupy the range just above the lab apps -- so 0x8A-0x8C (the
 * naive "next free after ROT_IF") actually COLLIDES with fm, and ROT_IF's own
 * 0x87-0x89 collides with mm (MID 0x1888). 0x93-0x95 sits in the gap above md
 * (0x90-0x92) and below hk (0x9A-), and is unused by any default app.
 * If you trim MISSION_GLOBAL_APPLIST to a lean demo set, these remain free.
 * Re-verify against the generated msgids of your actual build (verification doc).
 */
#ifndef CAM_IF_TOPICIDS_H
#define CAM_IF_TOPICIDS_H

#include "cam_if_topicid_values.h"

#define CAM_IF_MISSION_CMD_TOPICID             CAM_IF_MISSION_TIDVAL(CMD)
#define DEFAULT_CAM_IF_MISSION_CMD_TOPICID     0x93
#define CAM_IF_MISSION_SEND_HK_TOPICID         CAM_IF_MISSION_TIDVAL(SEND_HK)
#define DEFAULT_CAM_IF_MISSION_SEND_HK_TOPICID 0x94
#define CAM_IF_MISSION_HK_TLM_TOPICID          CAM_IF_MISSION_TIDVAL(HK_TLM)
#define DEFAULT_CAM_IF_MISSION_HK_TLM_TOPICID  0x95

#endif
