#ifndef __SEG_H__
#define __SEG_H__

#include <STC15F2K60S2.H>

/*
 * Seg_Buf[] 里放“字符编号”：0~9 就是数字，其余用下面的宏。
 * 小数点单独放在 Seg_Point[]（1 = 点亮）。
 */
#define SEG_OFF   10   /* 熄灭 */
#define SEG_LINE  11   /* -    */
#define SEG_A     12   /* A    */
#define SEG_b     13   /* b    */
#define SEG_C     14   /* C    */
#define SEG_c     15   /* c    */
#define SEG_d     16   /* d    */
#define SEG_E     17   /* E    */
#define SEG_F     18   /* F    */
#define SEG_H     19   /* H    */
#define SEG_h     20   /* h    */
#define SEG_J     21   /* J    */
#define SEG_L     22   /* L    */
#define SEG_N     23   /* N（倒 U 形，题目里的大写 N） */
#define SEG_n     24   /* n    */
#define SEG_o     25   /* o    */
#define SEG_P     26   /* P    */
#define SEG_r     27   /* r    */
#define SEG_t     28   /* t    */
#define SEG_U     29   /* U    */
#define SEG_u     30   /* u    */
#define SEG_y     31   /* y    */
/* 本题新增（第十二届国赛数据记录界面用） */
#define SEG_TOP   32   /* ‾ 只亮 a 段（最大值） */
#define SEG_BOT   33   /* _ 只亮 d 段（最小值） */

/* wela: 0~7 位置（左→右）；dula: 字符编号；point: 1 = 点亮小数点 */
void Seg_Disp(unsigned char wela, unsigned char dula, bit point);

#endif
