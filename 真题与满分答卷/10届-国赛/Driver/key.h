#ifndef __KEY_H__
#define __KEY_H__

#include <STC15F2K60S2.H>

/*
 * 按题目要求改这两个开关（每套答卷自己的 Driver/key.h）：
 *   KEY_MODE_BTN = 1 : 独立按键（J5 跳 BTN），只有 S4~S7
 *   KEY_MODE_BTN = 0 : 矩阵键盘（J5 跳 KBD），S4~S15
 *   KEY_USE_P34  = 1 : 矩阵再扫描 P34 列（S16~S19）。
 *                      用 NE555 测频（P34 接 Timer0）时必须为 0！
 */
#define KEY_MODE_BTN  0
#define KEY_USE_P34   1     /* 本题：要用 S16/S17，且未用 NE555，所以扫描 P34 列 */

/* S8 与 S9 同时按下时 Key_Read() 返回的特殊键值（仅矩阵模式） */
#define KEY_S8_S9     89

/* 返回按下的键号（4~19），无按键返回 0 */
unsigned char Key_Read(void);

#endif
