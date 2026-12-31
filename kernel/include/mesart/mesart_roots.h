#pragma once

#include "mesart/mesart_trust.h"

/* Returns the configured release signer, or the configured development signer
 * when no release signer is provisioned. Independent of Debug/Release builds;
 * returns null when neither signer is configured. */
const mesart_trust_root *mesart_kernel_trust_root(void);

