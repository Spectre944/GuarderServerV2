#pragma once
// Криптографические функции сервера: случайные числа, хеш токенов, пароли.
// Без зависимости от заголовков OpenSSL: системный генератор случайных чисел
// (BCryptGenRandom / getrandom), BLAKE2b и Argon2id из каталога argon2/.
#include <cstdint>
#include <cstddef>
#include <string>

namespace crypto
{
// Криптостойкие случайные байты. Бросает std::runtime_error при сбое.
void random_bytes(void* buf, size_t n);

// n случайных байт в виде hex-строки (2n символов).
std::string random_hex(size_t n);

// Случайное ненулевое 63-битное число (для session_token).
uint64_t random_u63();

std::string to_hex(const uint8_t* data, size_t n);

// BLAKE2b-256 от строки, в hex (64 символа). Используется для хранения токенов.
std::string blake2b256_hex(const std::string& data);

// Хеш пароля Argon2id в формате PHC ($argon2id$v=19$m=...,t=...,p=...$соль$хеш).
std::string hash_password(const std::string& password);

// Проверка пароля по строке PHC. false при несовпадении или повреждённом хеше.
bool verify_password(const std::string& password, const std::string& phc);

// Проверка с фиксированным фиктивным хешем: выравнивает время ответа,
// когда пользователь не найден. Всегда возвращает false.
bool verify_password_dummy(const std::string& password);
}
