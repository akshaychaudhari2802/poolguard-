# A tiny external project that uses an installed poolguard through find_package.
cmake_minimum_required(VERSION 3.21)
project(poolguard_consumer LANGUAGES C CXX)
find_package(poolguard 0.1 REQUIRED CONFIG)
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE poolguard::poolguard)
