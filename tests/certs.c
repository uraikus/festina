#define _POSIX_C_SOURCE 200809L

#include "certs.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "festrt.h"
#include "mbedtls/ecp.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"

static int random_for(void *unused, unsigned char *into, size_t length)
{
    (void)unused;
    festrt_random_bytes(into, length);
    return 0;
}

static bool write_file(const char *folder, const char *name, const unsigned char *text,
                       mode_t mode)
{
    char path[600];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *file = fopen(path, "w");
    if (file == NULL) {
        return false;
    }
    bool written = fputs((const char *)text, file) >= 0;
    written = fclose(file) == 0 && written;
    return written && chmod(path, mode) == 0;
}

static bool new_key(mbedtls_pk_context *key)
{
    mbedtls_pk_init(key);
    return mbedtls_pk_setup(key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) == 0 &&
           mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(*key), random_for,
                               NULL) == 0;
}

/* Writes a certificate for `subject`, signed by `issuer_key` in the name
 * of `issuer`; one for a server names localhost and 127.0.0.1. */
static bool certificate(const char *folder, const char *name, const char *subject,
                        mbedtls_pk_context *subject_key, const char *issuer,
                        mbedtls_pk_context *issuer_key, bool authority, const char *from,
                        const char *until)
{
    static const unsigned char address[4] = {127, 0, 0, 1};
    unsigned char serial[16], pem[4096];
    mbedtls_x509write_cert writer;
    mbedtls_x509_san_list by_address, by_name;
    memset(&by_address, 0, sizeof by_address);
    memset(&by_name, 0, sizeof by_name);
    by_address.node.type = MBEDTLS_X509_SAN_IP_ADDRESS;
    by_name.node.type = MBEDTLS_X509_SAN_DNS_NAME;
    by_name.next = &by_address;
    by_address.node.san.unstructured_name.p = (unsigned char *)(uintptr_t)address;
    by_address.node.san.unstructured_name.len = sizeof address;
    by_name.node.san.unstructured_name.p = (unsigned char *)(uintptr_t) "localhost";
    by_name.node.san.unstructured_name.len = 9;
    festrt_random_bytes(serial, sizeof serial);
    serial[0] = (unsigned char)((serial[0] & 0x7F) | 0x01); /* positive, and not zero */
    mbedtls_x509write_crt_init(&writer);
    mbedtls_x509write_crt_set_version(&writer, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&writer, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&writer, subject_key);
    mbedtls_x509write_crt_set_issuer_key(&writer, issuer_key);
    bool made =
        mbedtls_x509write_crt_set_subject_name(&writer, subject) == 0 &&
        mbedtls_x509write_crt_set_issuer_name(&writer, issuer) == 0 &&
        mbedtls_x509write_crt_set_serial_raw(&writer, serial, sizeof serial) == 0 &&
        mbedtls_x509write_crt_set_validity(&writer, from, until) == 0 &&
        mbedtls_x509write_crt_set_basic_constraints(&writer, authority ? 1 : 0, -1) == 0 &&
        mbedtls_x509write_crt_set_key_usage(&writer, authority
                                                         ? MBEDTLS_X509_KU_KEY_CERT_SIGN |
                                                               MBEDTLS_X509_KU_CRL_SIGN
                                                         : MBEDTLS_X509_KU_DIGITAL_SIGNATURE) ==
            0 &&
        (authority ||
         mbedtls_x509write_crt_set_subject_alternative_name(&writer, &by_name) == 0) &&
        mbedtls_x509write_crt_pem(&writer, pem, sizeof pem, random_for, NULL) == 0 &&
        write_file(folder, name, pem, 0644);
    mbedtls_x509write_crt_free(&writer);
    return made;
}

static bool key_file(const char *folder, const char *name, mbedtls_pk_context *key)
{
    unsigned char pem[2048];
    /* Only its owner may read a key, or PostgreSQL will not use it. */
    return mbedtls_pk_write_key_pem(key, pem, sizeof pem) == 0 &&
           write_file(folder, name, pem, 0600);
}

bool certs_write(const char *folder)
{
    static const char *const ours = "CN=Festina Test Authority,O=Festina tests";
    static const char *const other = "CN=Another Authority,O=Festina tests";
    static const char *const server = "CN=localhost,O=Festina tests";
    static const char *const from = "20200101000000", *const until = "20991231235959";
    mbedtls_pk_context authority, stranger, key, second;
    bool made = new_key(&authority) && new_key(&stranger) && new_key(&key) &&
                new_key(&second) &&
                certificate(folder, "renewed.pem", server, &second, other, &stranger, false,
                            from, until) &&
                key_file(folder, "renewed.key", &second) &&
                certificate(folder, "ca.pem", ours, &authority, ours, &authority, true, from,
                            until) &&
                certificate(folder, "other-ca.pem", other, &stranger, other, &stranger, true,
                            from, until) &&
                certificate(folder, "server.pem", server, &key, ours, &authority, false, from,
                            until) &&
                key_file(folder, "server.key", &key) &&
                certificate(folder, "expired.pem", server, &key, ours, &authority, false,
                            "20010101000000", "20011231235959") &&
                key_file(folder, "expired.key", &key) &&
                certificate(folder, "future.pem", server, &key, ours, &authority, false,
                            "20900101000000", "20991231235959") &&
                key_file(folder, "future.key", &key);
    mbedtls_pk_free(&authority);
    mbedtls_pk_free(&stranger);
    mbedtls_pk_free(&key);
    mbedtls_pk_free(&second);
    return made;
}
