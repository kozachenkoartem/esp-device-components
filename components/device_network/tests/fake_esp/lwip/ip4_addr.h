#pragma once
#define IP4_ADDR(ip, a, b, c, d) ((ip)->addr = (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(c) << 8) | uint32_t(d))
