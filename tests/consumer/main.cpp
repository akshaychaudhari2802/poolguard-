#include <cstdio>
#include <poolguard/poolguard.hpp>
#include <vector>

int main() {
  poolguard::Slab slab;
  std::vector<int, poolguard::StdAllocator<int, poolguard::Slab>> v{
      poolguard::StdAllocator<int, poolguard::Slab>(slab)};
  for (int i = 0; i < 1000; ++i) v.push_back(i);
  std::printf("consumer ok: poolguard %s, %zu values\n", POOLGUARD_VERSION_STRING, v.size());
  return v.back() == 999 ? 0 : 1;
}
