# Сборка для проверки под Linux (основная сборка — gusard.sln в Visual Studio).
#   cmake -S . -B build && cmake --build build -j
cmake_minimum_required(VERSION 3.16)
project(gusard CXX C)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)
find_library(ODBC_LIB odbc REQUIRED)

set(ARGON2 gusard/argon2)
add_library(argon2 STATIC
  ${ARGON2}/argon2.c ${ARGON2}/core.c ${ARGON2}/encoding.c ${ARGON2}/ref.c
  ${ARGON2}/thread.c ${ARGON2}/blake2/blake2b.c)
target_include_directories(argon2 PUBLIC ${ARGON2})

add_library(civetweb STATIC gusard/civet/civetweb.c)
target_compile_definitions(civetweb PRIVATE USE_IPV6 OPENSSL_API_3_0)
target_link_libraries(civetweb PUBLIC Threads::Threads ${CMAKE_DL_LIBS})

add_executable(gusard
  gusard/gusard.cpp gusard/config.cpp gusard/log.cpp gusard/crypto.cpp gusard/db.cpp
  gusard/http.cpp gusard/auth.cpp gusard/users.cpp gusard/devices.cpp gusard/sessions.cpp gusard/events.cpp gusard/measurements.cpp
  gusard/routes.cpp gusard/nano/nanodbc.cpp)
target_include_directories(gusard PRIVATE gusard)
target_compile_options(gusard PRIVATE -Wall -Wextra)
target_link_libraries(gusard PRIVATE argon2 civetweb ${ODBC_LIB} Threads::Threads)
