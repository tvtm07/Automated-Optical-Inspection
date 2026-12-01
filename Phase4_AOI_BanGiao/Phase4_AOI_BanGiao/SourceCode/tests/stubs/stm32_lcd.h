#ifndef TEST_LCD_STUB_H
#define TEST_LCD_STUB_H
#include <stdint.h>
#define UTIL_LCD_COLOR_YELLOW 0xFFFFFF00U
void UTIL_LCD_DrawRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
#endif
