/*
 * Test stub of the sems log.h, for module_test: g729.cpp is built against it instead of
 * libsems. Messages are printed to stderr and kept for the test to check.
 */
#pragma once

enum { L_ERR = 0, L_WARN, L_INFO, L_DBG };

void sems_stub_log(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#define ERROR(fmt, ...) sems_stub_log(L_ERR, fmt, ##__VA_ARGS__)
#define WARN(fmt, ...)  sems_stub_log(L_WARN, fmt, ##__VA_ARGS__)
#define INFO(fmt, ...)  sems_stub_log(L_INFO, fmt, ##__VA_ARGS__)
#define DBG(fmt, ...)   sems_stub_log(L_DBG, fmt, ##__VA_ARGS__)
