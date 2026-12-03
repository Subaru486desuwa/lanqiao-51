/*
 * DS1302 驱动：底层三个函数为竞赛官方提供的代码片段，
 * Set_Rtc / Read_Rtc 为自己补充的时分秒读写接口。
 */
#include "ds1302.h"
#include <intrins.h>

sbit SCK = P1^7;
sbit SDA = P2^3;
sbit RST = P1^3;

/* ---------------- 官方提供 ---------------- */
void Write_Ds1302(unsigned char temp)
{
	unsigned char i;
	for (i = 0; i < 8; i++)
	{
		SCK = 0;
		SDA = temp & 0x01;
		temp >>= 1;
		SCK = 1;
	}
}

void Write_Ds1302_Byte(unsigned char address, unsigned char dat)
{
	RST = 0;	_nop_();
	SCK = 0;	_nop_();
	RST = 1; 	_nop_();
	Write_Ds1302(address);
	Write_Ds1302(dat);
	RST = 0;
}

unsigned char Read_Ds1302_Byte(unsigned char address)
{
	unsigned char i, temp = 0x00;
	RST = 0;	_nop_();
	SCK = 0;	_nop_();
	RST = 1;	_nop_();
	Write_Ds1302(address);
	for (i = 0; i < 8; i++)
	{
		SCK = 0;
		temp >>= 1;
		if (SDA)
			temp |= 0x80;
		SCK = 1;
	}
	RST = 0;	_nop_();
	SCK = 0;	_nop_();
	SCK = 1;	_nop_();
	SDA = 0;	_nop_();
	SDA = 1;	_nop_();
	return temp;
}

/* ---------------- 自己补充 ---------------- */
void Set_Rtc(unsigned char *ucRtc)
{
	unsigned char i;

	EA = 0;
	Write_Ds1302_Byte(0x8e, 0x00);                      /* 关写保护 */
	Write_Ds1302_Byte(0x80, 0x80);                      /* 先暂停时钟（CH=1），防止写的过程中进位 */
	for (i = 0; i < 3; i++)                             /* 依次写 时(0x84) 分(0x82) 秒(0x80，同时 CH=0 启动) */
		Write_Ds1302_Byte(0x84 - 2 * i, ucRtc[i] / 10 * 16 + ucRtc[i] % 10);
	Write_Ds1302_Byte(0x8e, 0x80);                      /* 开写保护 */
	EA = 1;
}

void Read_Rtc(unsigned char *ucRtc)
{
	unsigned char i, temp;

	EA = 0;                                             /* 读时序期间关中断，防止数码管刷新改 P2 */
	for (i = 0; i < 3; i++)
	{
		temp = Read_Ds1302_Byte(0x85 - 2 * i);
		ucRtc[i] = temp / 16 * 10 + temp % 16;
	}
	EA = 1;
}
