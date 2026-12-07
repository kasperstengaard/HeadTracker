#pragma once
extern int test_ppm_stopped;
static inline void PpmOut_startStop(bool stop = false) { test_ppm_stopped = stop; }
