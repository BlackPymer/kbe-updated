cmake_minimum_required(VERSION 3.16)

# Convenience wrapper: the real project lives in sources/.
project(KBEStudio VERSION 0.5.0 LANGUAGES C CXX)

enable_testing()
add_subdirectory(sources)
