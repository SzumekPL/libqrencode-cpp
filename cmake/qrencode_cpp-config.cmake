include(CMakeFindDependencyMacro)
find_dependency(Threads) # libqrencode links Threads::Threads when built with pthreads
include("${CMAKE_CURRENT_LIST_DIR}/qrencode_cpp-targets.cmake")
