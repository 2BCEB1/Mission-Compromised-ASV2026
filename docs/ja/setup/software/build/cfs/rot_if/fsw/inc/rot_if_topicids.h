/* ROT_IF Application Topic IDs
 * MID derivation (mainline nasa/cFS @ d74cc5e):
 *   CMD MID = 0x1800 | topic ; TLM MID = 0x0800 | topic ; APID = MID & 0x7FF
 *   CMD 0x87 -> MID 0x1887 (APID 135) ; SEND_HK 0x88 -> MID 0x1888 (APID 136)
 *   HK_TLM 0x89 -> MID 0x0889 (APID 137)
 * Free vs existing lab apps (to_lab 0x80/0x81, sample_app 0x82/0x83, ci_lab 0x84-0x86)
 * and cFE core (low decimal).
 */
#ifndef ROT_IF_TOPICIDS_H
#define ROT_IF_TOPICIDS_H

#include "rot_if_topicid_values.h"

#define ROT_IF_MISSION_CMD_TOPICID             ROT_IF_MISSION_TIDVAL(CMD)
#define DEFAULT_ROT_IF_MISSION_CMD_TOPICID     0x87
#define ROT_IF_MISSION_SEND_HK_TOPICID         ROT_IF_MISSION_TIDVAL(SEND_HK)
#define DEFAULT_ROT_IF_MISSION_SEND_HK_TOPICID 0x88
#define ROT_IF_MISSION_HK_TLM_TOPICID          ROT_IF_MISSION_TIDVAL(HK_TLM)
#define DEFAULT_ROT_IF_MISSION_HK_TLM_TOPICID  0x89

#endif
