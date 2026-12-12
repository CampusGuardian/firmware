#pragma once
#include <stddef.h>
#include <stdint.h>
bool masterEspNowProvisionNode(const char *deviceId, const char *deviceKeyBase64Url, uint32_t keyVersion);
bool masterEspNowGetProvisioningStatus(char *out, size_t capacity);
