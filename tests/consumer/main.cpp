#include <cstdio>
#include <poolguard/poolguard.hpp>
#include <list>

int main() {
  poolguard::Pool pool;
  std::list<int, poolguard::StdAllocator<int, poolguard::Pool>> v{
      poolguard::StdAllocator<int, poolguard::Pool>(pool)};
  for (int i = 0; i < 1000; ++i) v.push_back(i);
  std::printf("consumer ok: %zu values\n", v.size());
  return v.back() == 999 ? 0 : 1;
}
