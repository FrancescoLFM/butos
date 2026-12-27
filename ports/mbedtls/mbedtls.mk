# Flags for the programs using ports/mbedtls; include it after mk/libc.mk (or
# set ROOT) and link $(MBEDTLS_LIB), built by "$(MAKE) -C ports/mbedtls"
MBEDTLS_DIR    := $(ROOT)/ports/mbedtls
MBEDTLS_LIB    := $(MBEDTLS_DIR)/build/libmbedtls.a
MBEDTLS_CFLAGS := -isystem $(MBEDTLS_DIR)/src/include \
                  -isystem $(MBEDTLS_DIR)/src/tf-psa-crypto/include \
                  -isystem $(MBEDTLS_DIR)/src/tf-psa-crypto/drivers/builtin/include \
                  -DMBEDTLS_CONFIG_FILE='"$(MBEDTLS_DIR)/config/mbedtls_config.h"' \
                  -DTF_PSA_CRYPTO_CONFIG_FILE='"$(MBEDTLS_DIR)/config/crypto_config.h"'
