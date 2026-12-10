/* No game or GPU required. Exercise the software estimate compiled into ordinary
   game modules; the reference finds an integer square root by bisection, without
   using either the production table or host floating-point math. */
#include "cpu_helpers.c"
#include <stdio.h>

static u32 reference_bucket(u32 bucket){
  u32 x = bucket < 256 ? 2 * bucket + 1 : 4 * (bucket / 2) + 2;
  u32 limit = ((1u << 28) - 1) / x;
  u32 lo = 0, hi = 1025;
  while(hi - lo > 1){
    u32 mid = (lo + hi) / 2;
    if(mid * mid <= limit) lo = mid; else hi = mid;
  }
  return ((lo < 512 ? 512 : lo) + 1) / 2;
}

static int check(const char* kind, u64 input, u64 got, u64 want){
  if(got == want) return 1;
  fprintf(stderr, "%s(%llx): got %llx, expected %llx\n", kind,
          (unsigned long long)input, (unsigned long long)got, (unsigned long long)want);
  return 0;
}

int main(void){
  static const u32 fp32[][2] = {
    {0x00000000u, 0x7F800000u},
    {0x80000000u, 0xFF800000u},
    {0x7F800000u, 0x00000000u},
    {0xFF800000u, 0x7FC00000u},
    {0xBF800000u, 0x7FC00000u},
    {0x7F812345u, 0x7FC12345u},
    {0xFFC12345u, 0xFFC12345u},
    {0x00000001u, 0x64B48000u},
    {0x007FFFFFu, 0x5F000000u},
    {0x00800000u, 0x5EFF8000u},
    {0x3F800000u, 0x3F7F8000u},
    {0x40000000u, 0x3F348000u},
    {0x7F7FFFFFu, 0x1F800000u}
  };
  static const u64 fp64[][2] = {
    {0x0000000000000000ull, 0x7FF0000000000000ull},
    {0x8000000000000000ull, 0xFFF0000000000000ull},
    {0x7FF0000000000000ull, 0x0000000000000000ull},
    {0xFFF0000000000000ull, 0x7FF8000000000000ull},
    {0xBFF0000000000000ull, 0x7FF8000000000000ull},
    {0x7FF0123456789ABCull, 0x7FF8123456789ABCull},
    {0xFFF8123456789ABCull, 0xFFF8123456789ABCull},
    {0x0000000000000001ull, 0x617FF00000000000ull},
    {0x000FFFFFFFFFFFFFull, 0x5FE0000000000000ull},
    {0x0010000000000000ull, 0x5FDFF00000000000ull},
    {0x3FF0000000000000ull, 0x3FEFF00000000000ull},
    {0x4000000000000000ull, 0x3FE6900000000000ull},
    {0x7FEFFFFFFFFFFFFFull, 0x1FF0000000000000ull}
  };
  for(u32 bucket = 0; bucket < 512; ++bucket){
    u32 lo = bucket << 23, hi = lo | 0x7fffffu;
    u32 want = bucket < 128 ? 0xffffffffu : reference_bucket(bucket) << 23;
    if(!check("URSQRTE", lo, ursqrte32(lo), want) ||
       !check("URSQRTE", hi, ursqrte32(hi), want)) return 1;
    if(bucket < 128) continue;
    u32 est = reference_bucket(bucket);
    if(!check("bucket", bucket, rsqrt_est(bucket), est)) return 1;
    for(int width = 32; width <= 64; width += 32){
      unsigned fbits = width == 32 ? 23 : 52;
      unsigned exponent = (width == 32 ? 127 : 1023) + (bucket >= 256);
      unsigned shift = fbits - (bucket < 256 ? 7 : 8);
      u64 frac = (u64)(bucket - (bucket < 256 ? 128 : 256)) << shift;
      u64 val = ((u64)exponent << fbits) | frac, last = val | ((1ull << shift) - 1);
      u64 result = ((u64)(((width == 32 ? 380u : 3068u) - exponent) / 2) << fbits)
                 | ((u64)(est & 255u) << (fbits - 8));
      if(!check("FRSQRTE", val, rsqrte_bits(val, width), result) ||
         !check("FRSQRTE", last, rsqrte_bits(last, width), result)) return 1;
    }
  }
  for(unsigned i = 0; i < sizeof(fp32) / sizeof(fp32[0]); ++i)
    if(!check("FRSQRTE S", fp32[i][0], rsqrte_bits(fp32[i][0], 32), fp32[i][1])) return 1;
  for(unsigned i = 0; i < sizeof(fp64) / sizeof(fp64[0]); ++i)
    if(!check("FRSQRTE D", fp64[i][0], rsqrte_bits(fp64[i][0], 64), fp64[i][1])) return 1;
  puts("All 384 integer buckets and their FP/unsigned boundaries match.");
  return 0;
}
