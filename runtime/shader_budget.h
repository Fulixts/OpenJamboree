/* Rate-limit background shader translation on the submission thread. */
#ifndef SWR_SHADER_BUDGET_H
#define SWR_SHADER_BUDGET_H
#include <stdint.h>
static inline int swr_warm_slice_due(uint64_t elapsed_ns, int new_frame){
  /* One slice per frame, at most 60/s. Keep a trickle before any frames arrive. */
  return elapsed_ns >= (new_frame ? 16666666ull : 100000000ull);
}
#endif
