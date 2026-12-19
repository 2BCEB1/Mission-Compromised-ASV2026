/* ROT_IF command function codes */
#ifndef DEFAULT_ROT_IF_FCNCODE_VALUES_H
#define DEFAULT_ROT_IF_FCNCODE_VALUES_H

#define ROT_IF_CCVAL(x) ROT_IF_FunctionCode_##x

/*
 * 割り当て方針
 *   0x00-0x0F  運用コマンド
 *   0x10-0x1F  整備・工場調整用（ICD 附属書 C）
 */
enum ROT_IF_FunctionCode_
{
    ROT_IF_FunctionCode_NOOP      = 0x00,
    ROT_IF_FunctionCode_SET_ANGLE = 0x01,  /**< 絶対角の直接指定 */
    ROT_IF_FunctionCode_SET_MODE  = 0x02,  /**< 姿勢モード 0=NADIR 1=TARGET 2=SUN_SAFE */
    ROT_IF_FunctionCode_TRACK_EN  = 0x03,
    ROT_IF_FunctionCode_TRACK_DIS = 0x04,
    ROT_IF_FunctionCode_SAFE_MODE = 0x05,  /**< 姿勢安全インターロックの投入/解除 */
    ROT_IF_FunctionCode_SET_LIMIT = 0x08,  /**< 安全限界角の変更 */
};

#endif
