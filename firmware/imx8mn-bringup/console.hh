#pragma once

// printf-style output to the console, safe to call from any core (after the MMU is on)
void log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
