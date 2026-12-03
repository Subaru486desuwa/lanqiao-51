#include "key.h"

#if KEY_MODE_BTN

/* ---------------- 独立按键：P33=S4 P32=S5 P31=S6 P30=S7 ---------------- */
unsigned char Key_Read(void)
{
	unsigned char temp = 0;

	if (P33 == 0) temp = 4;
	if (P32 == 0) temp = 5;
	if (P31 == 0) temp = 6;
	if (P30 == 0) temp = 7;

	return temp;
}

#else

/*
 * ---------------- 矩阵键盘 ----------------
 *   列（输出）: P44 -> S4~S7   P42 -> S8~S11   P35 -> S12~S15   P34 -> S16~S19
 *   行（输入）: P33 -> S4/8/12/16  P32 -> S5/9/13/17  P31 -> S6/10/14/18  P30 -> S7/11/15/19
 *
 * P30/P31 同时是串口 RXD/TXD：每扫一列前先确认 P30 没被串口数据拉低，
 * 否则本次直接返回 0，避免把串口数据当成按键。
 */
unsigned char Key_Read(void)
{
	unsigned char temp = 0;

	/* 第 1 列：S4~S7 */
	P44 = 1; P42 = 1; P35 = 1;
	if (P30 == 0) return 0;
	P44 = 0;
	if (P30 == 0) temp = 7;
	if (P31 == 0) temp = 6;
	if (P32 == 0) temp = 5;
	if (P33 == 0) temp = 4;

	/* 第 2 列：S8~S11 */
	P44 = 1; P42 = 1; P35 = 1;
	if (P30 == 0) return 0;
	P42 = 0;
	if (P30 == 0) temp = 11;
	if (P31 == 0) temp = 10;
	if ((P32 == 0) && (P33 == 0))
	{
		P42 = 1;
		return KEY_S8_S9;              /* S8+S9 组合键 */
	}
	if (P32 == 0) temp = 9;
	if (P33 == 0) temp = 8;

	/* 第 3 列：S12~S15 */
	P44 = 1; P42 = 1; P35 = 1;
	if (P30 == 0) return 0;
	P35 = 0;
	if (P30 == 0) temp = 15;
	if (P31 == 0) temp = 14;
	if (P32 == 0) temp = 13;
	if (P33 == 0) temp = 12;

#if KEY_USE_P34
	/* 第 4 列：S16~S19（与 NE555 测频冲突） */
	P44 = 1; P42 = 1; P35 = 1; P34 = 1;
	if (P30 == 0) return 0;
	P34 = 0;
	if (P30 == 0) temp = 19;
	if (P31 == 0) temp = 18;
	if (P32 == 0) temp = 17;
	if (P33 == 0) temp = 16;
	P34 = 1;
#endif

	P44 = 1; P42 = 1; P35 = 1;
	return temp;
}

#endif
