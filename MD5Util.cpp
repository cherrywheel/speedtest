#include "MD5Util.h"
#include <cstdio>

std::string MD5Util::hexDigest(const std::string &str) {
    unsigned char d[MD5_DIGEST_LENGTH];
    MD5_CTX ctx;
    MD5_Init(&ctx);
    MD5_Update(&ctx, str.c_str(), str.size());
    MD5_Final(d, &ctx);

    char hex[33];
    for (int i = 0; i < 16; i++)
        snprintf(&hex[i * 2], 3, "%02x", d[i]);

    return std::string(hex, 32);
}
