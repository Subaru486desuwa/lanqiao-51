#include "uart.h"
#include <stdio.h>

/*
 * 本题改动：题目要求 4800bps（模板默认 9600bps）。
 * 定时器 2 改用 1T 模式：重装值 = 65536 - 12000000/4/4800 = 64911 = 0xFD8F，无误差。
 */
void Uart1_Init(void)		/* 4800bps@12.000MHz（STC-ISP 生成） */
{
	SCON = 0x50;		/* 8 位数据，可变波特率，允许接收 */
	AUXR |= 0x01;		/* 串口 1 选择定时器 2 为波特率发生器 */
	AUXR |= 0x04;		/* 定时器 2 时钟 1T 模式 */
	T2L = 0x8F;
	T2H = 0xFD;
	AUXR |= 0x10;		/* 启动定时器 2 */
	ES = 1;
	EA = 1;
}

/* 重定向 putchar，之后直接用 printf 发送（Keil 里单字节用 %bu/%bd，int 用 %u/%d） */
char putchar(char ch)
{
	SBUF = ch;
	while (TI == 0);
	TI = 0;
	return ch;
}
