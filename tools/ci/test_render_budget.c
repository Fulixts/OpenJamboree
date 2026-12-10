/* Player reports: keep poor frame rates from triggering a resolution increase,
   and permit bounded shader warm-up without needing another present to arrive. */
#include <assert.h>
#include "render_scale.h"
#include "shader_budget.h"
int main(void){
  assert(!swr_res_can_raise(5.1, 0.0, 0.25)); /* observed in the Intel hybrid report */
  assert(!swr_res_can_raise(28.4, 0.0, 0.2));
  assert(swr_res_can_raise(30.0, 0.03, 0.60));
  assert(!swr_res_can_raise(60.0, 0.07, 0.2));
  assert(!swr_res_can_raise(60.0, 0.0, 0.90));
  assert(!swr_warm_slice_due(1000000, 1));
  assert(swr_warm_slice_due(17000000, 1));
  assert(!swr_warm_slice_due(17000000, 0));
  assert(!swr_warm_slice_due(99000000, 0));
  assert(swr_warm_slice_due(100000000, 0));
  return 0;
}
