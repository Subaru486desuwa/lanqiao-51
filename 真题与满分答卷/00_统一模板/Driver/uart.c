#include "uart.h"
#include <stdio.h>

void Uart1_Init(void)		/* 9600bps@12.000MHz（STC-ISP 生成） */
{
	SCON = 0x50;		/* 8 位数据，可变波特率，允许接收 */
	AUXR |= 0x01;		/* 串口 1 选择定时器 2 为波特率发生器 */
	AUXR &= 0xFB;		/* 定时器 2 时钟 12T 模式 */
	T2L = 0xE6;
	T2H = 0xFF;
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
