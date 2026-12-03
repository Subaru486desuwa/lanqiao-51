/*
 * DS18B20 单总线驱动：底层函数为竞赛官方提供的代码片段（12MHz 1T 已适配），
 * 每一个时隙加了 EA=0/EA=1 保护，防止 1ms 中断打断时序导致偶发读错。
 */
#include "onewire.h"

sbit DQ = P1^4;

/* ---------------- 官方提供 ---------------- */
void Delay_OneWire(unsigned int t)
{
	unsigned char i;
	while (t--)
	{
		for (i = 0; i < 12; i++);
	}
}

void Write_DS18B20(unsigned char dat)
{
	unsigned char i;
	for (i = 0; i < 8; i++)
	{
		EA = 0;
		DQ = 0;
		DQ = dat & 0x01;
		Delay_OneWire(5);
		DQ = 1;
		EA = 1;
		dat >>= 1;
	}
	Delay_OneWire(5);
}

unsigned char Read_DS18B20(void)
{
	unsigned char i;
	unsigned char dat = 0;

	for (i = 0; i < 8; i++)
	{
		EA = 0;
		DQ = 0;
		dat >>= 1;
		DQ = 1;
		if (DQ)
			dat |= 0x80;
		Delay_OneWire(5);
		EA = 1;
	}
	return dat;
}

bit init_ds18b20(void)
{
	bit initflag = 0;

	EA = 0;
	DQ = 1;
	Delay_OneWire(12);
	DQ = 0;
	Delay_OneWire(80);
	DQ = 1;
	Delay_OneWire(10);
	initflag = DQ;
	Delay_OneWire(5);
	EA = 1;

	return initflag;
}

/* ---------------- 自己补充 ---------------- */
float rd_temperature(void)
{
	unsigned char low, high;

	init_ds18b20();
	Write_DS18B20(0xcc);          /* 跳过 ROM */
	Write_DS18B20(0x44);          /* 启动温度转换 */

	init_ds18b20();
	Write_DS18B20(0xcc);
	Write_DS18B20(0xbe);          /* 读暂存器 */
	low  = Read_DS18B20();
	high = Read_DS18B20();

	return (float)((int)((high << 8) | low)) * 0.0625;   /* 12 位精度，0.0625℃/LSB */
}
