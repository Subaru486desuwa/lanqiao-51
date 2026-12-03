#ifndef __ONEWIRE_H__
#define __ONEWIRE_H__

#include <STC15F2K60S2.H>

/*
 * 启动一次温度转换并读回“上一次”转换的结果（单位 ℃）。
 * 上电默认值是 85℃：main 里要先调用一次再延时 750ms，之后的读数才有效。
 */
float rd_temperature(void);

#endif
