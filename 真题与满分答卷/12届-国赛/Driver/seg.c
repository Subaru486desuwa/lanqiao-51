#include "seg.h"

/* 共阳数码管段码（低电平点亮，bit0~bit7 = a b c d e f g dp），放 code 区不占 RAM */
code unsigned char Seg_Table[] = {
	0xc0, 0xf9, 0xa4, 0xb0, 0x99, 0x92, 0x82, 0xf8, 0x80, 0x90, /* 0~9  */
	0xff, /* 10 熄灭 */
	0xbf, /* 11 -    */
	0x88, /* 12 A    */
	0x83, /* 13 b    */
	0xc6, /* 14 C    */
	0xa7, /* 15 c    */
	0xa1, /* 16 d    */
	0x86, /* 17 E    */
	0x8e, /* 18 F    */
	0x89, /* 19 H    */
	0x8b, /* 20 h    */
	0xe1, /* 21 J    */
	0xc7, /* 22 L    */
	0xc8, /* 23 N    */
	0xab, /* 24 n    */
	0xa3, /* 25 o    */
	0x8c, /* 26 P    */
	0xaf, /* 27 r    */
	0x87, /* 28 t    */
	0xc1, /* 29 U    */
	0xe3, /* 30 u    */
	0x91, /* 31 y    */
	0xfe, /* 32 ‾（本题新增：只亮 a 段） */
	0xf7  /* 33 _（本题新增：只亮 d 段） */
};

/* 只在 1ms 定时器中断里调用（每次刷新一位） */
void Seg_Disp(unsigned char wela, unsigned char dula, bit point)
{
	/* 1. 消影：先让段选全灭 */
	P0 = 0xff;
	P2 &= 0x1f; P2 |= 0xe0; P2 &= 0x1f;

	/* 2. 位选 */
	P0 = 0x01 << wela;
	P2 &= 0x1f; P2 |= 0xc0; P2 &= 0x1f;

	/* 3. 段选 */
	P0 = Seg_Table[dula];
	if (point)
		P0 &= 0x7f;
	P2 &= 0x1f; P2 |= 0xe0; P2 &= 0x1f;
}
