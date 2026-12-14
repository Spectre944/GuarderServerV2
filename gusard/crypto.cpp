#include "crypto.h"

#include <stdexcept>
#include <vector>

extern "C" {
#include "argon2/argon2.h"
#include "argon2/blake2/blake2.h"
}

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#else
#include <sys/random.h>
#include <cerrno>
#endif

namespace crypto
{
// Параметры Argon2id: рекомендация OWASP (19 МиБ, 2 прохода, 1 поток).
// Около 30–60 мс на вход на обычном сервере.
static const uint32_t ARGON_T = 2;
static const uint32_t ARGON_M = 19 * 1024; // КиБ
static const uint32_t ARGON_P = 1;
static const size_t SALT_LEN = 16;
static const size_t HASH_LEN = 32;

void random_bytes(void* buf, size_t n)
{
#ifdef _WIN32
    NTSTATUS st = BCryptGenRandom(nullptr, static_cast<PUCHAR>(buf), static_cast<ULONG>(n),
                                  BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (st != 0)
        throw std::runtime_error("BCryptGenRandom failed");
#else
    auto* p = static_cast<unsigned char*>(buf);
    size_t done = 0;
    while (done < n)
    {
        ssize_t r = getrandom(p + done, n - done, 0);
        if (r < 0)
        {
            if (errno == EINTR)
                continue;
            throw std::runtime_error("getrandom failed");
        }
        done += static_cast<size_t>(r);
    }
#endif
}

std::string to_hex(const uint8_t* data, size_t n)
{
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.resize(n * 2);
    for (size_t i = 0; i < n; ++i)
    {
        out[2 * i] = digits[data[i] >> 4];
        out[2 * i + 1] = digits[data[i] & 0x0f];
    }
    return out;
}

std::string random_hex(size_t n)
{
    std::vector<uint8_t> buf(n);
    random_bytes(buf.data(), n);
    return to_hex(buf.data(), n);
}

uint64_t random_u63()
{
    uint64_t v = 0;
    do
    {
        random_bytes(&v, sizeof(v));
        v &= 0x7fffffffffffffffULL;
    } while (v == 0);
    return v;
}

std::string blake2b256_hex(const std::string& data)
{
    uint8_t out[32];
    if (blake2b(out, sizeof(out), data.data(), data.size(), nullptr, 0) != 0)
        throw std::runtime_error("blake2b failed");
    return to_hex(out, sizeof(out));
}

std::string hash_password(const std::string& password)
{
    uint8_t salt[SALT_LEN];
    random_bytes(salt, sizeof(salt));
    size_t enc_len = argon2_encodedlen(ARGON_T, ARGON_M, ARGON_P, SALT_LEN, HASH_LEN, Argon2_id);
    std::string encoded(enc_len, '\0');
    int rc = argon2id_hash_encoded(ARGON_T, ARGON_M, ARGON_P, password.data(), password.size(),
                                   salt, sizeof(salt), HASH_LEN, &encoded[0], encoded.size());
    if (rc != ARGON2_OK)
        throw std::runtime_error(std::string("argon2 hash failed: ") + argon2_error_message(rc));
    encoded.resize(std::char_traits<char>::length(encoded.c_str()));
    return encoded;
}

bool verify_password(const std::string& password, const std::string& phc)
{
    if (phc.rfind("$argon2id$", 0) != 0)
        return false;
    return argon2id_verify(phc.c_str(), password.data(), password.size()) == ARGON2_OK;
}

bool verify_password_dummy(const std::string& password)
{
    static const std::string dummy = hash_password("guarder-dummy-password");
    verify_password(password, dummy);
    return false;
}
}
