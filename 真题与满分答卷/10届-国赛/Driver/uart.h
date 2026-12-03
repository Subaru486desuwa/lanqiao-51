#ifndef __UART_H__
#define __UART_H__

#include <STC15F2K60S2.H>

/* 串口 1：4800bps@12MHz（本题要求，模板为 9600），8N1，定时器 2 作波特率发生器（T1 作 1ms 节拍） */
void Uart1_Init(void);

#endif
