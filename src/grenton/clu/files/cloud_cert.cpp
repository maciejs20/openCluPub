// Generated TFTP file CLOUD-PUBLIC.CRT of volume a:: the public cloud certificate the CLU serves (P-13). Constant data,
// grenton task.

#include "grenton/clu/files/cloud_cert.h"

#include <cstring>

namespace grenton
{
namespace
{

// Samopodpisany PEM z pomiaru P-13 (CN=Cert, O=mbed TLS, C=UK, CRLF).
// OM nie sprawdza treści: niepusty plik kończy konfigurację chmury i nie
// rejestruje panelu w AWS. Klucza prywatnego tu nie ma.
constexpr char kPem[] =
    "-----BEGIN CERTIFICATE-----\r\n"
    "MIIDQTCCAimgAwIBAgIUE37YniQlVNpIUCxVM+yqV2wF7I8wDQYJKoZIhvcNAQEL\r\n"
    "BQAwLzENMAsGA1UEAwwEQ2VydDERMA8GA1UECgwIbWJlZCBUTFMxCzAJBgNVBAYT\r\n"
    "AlVLMCAXDTI2MTAwNjE1MDE1MFoYDzIwNTEwNTI4MTUwMTUwWjAvMQ0wCwYDVQQD\r\n"
    "DARDZXJ0MREwDwYDVQQKDAhtYmVkIFRMUzELMAkGA1UEBhMCVUswggEiMA0GCSqG\r\n"
    "SIb3DQEBAQUAA4IBDwAwggEKAoIBAQCmDF73xE2K4+Dmd1pJ3bedjYkOnxgOJS7X\r\n"
    "SRg781DOUOdt55VBdsQhyb9ar4Wi5sFtlF41MJiV5EftHxn8z3v5QqS9mnMrVYGi\r\n"
    "x6KBKM+yCvetd9ZwZu7fvk+GOtwMC8S/Suve8SGKFKNuKVTF3OQOCUgjxiaKGw3I\r\n"
    "HKAnZiZcjlEezQyYcDa1kd6qmapTLehP37awJDZrNjkIVjAJct8kzgwHUMAYBdMZ\r\n"
    "b1e/eYyrfp65vQg7CPsa8nz//MnXxRUbbD9kFsK82xcvqwAoXdGjylW3Yc2tcjY2\r\n"
    "L+BcHLtSaHF8JRoy6TCrxujBTDPLfuhINlmOtyJSEEs6i9e/2UajAgMBAAGjUzBR\r\n"
    "MB0GA1UdDgQWBBSCZoMhPcYaSYJD9IlYd5EZFZ+AwDAfBgNVHSMEGDAWgBSCZoMh\r\n"
    "PcYaSYJD9IlYd5EZFZ+AwDAPBgNVHRMBAf8EBTADAQH/MA0GCSqGSIb3DQEBCwUA\r\n"
    "A4IBAQBAGkRKtYAa06+3PrNR2l0zPXDx3aoC/jvaLZ2A+PeDFdZUKBKuV8hhaYDp\r\n"
    "t2Cqv5Wq10VO4BbX86gurhfRFpzYChpUdoSzRlqnfFFTfj38QJ6zfkfjtjkFeDTJ\r\n"
    "51IytsXyeYUHCyjtCsjFnMKUiul46biNLJr4afVAAVjFFRcOvDsVcroTnsd5sEms\r\n"
    "ZzU/8EjRXPy5kPK4wZVYUcjAXsuPHflHWE79s5uprI1uqH9JDgetTwCxRFV3GeiK\r\n"
    "ZMnr8uUaa/wei3Wv00LAymyt6Tu91+8lRJab1fD9mTAeQLEJC8dBXRZFM6aWtvYz\r\n"
    "EEYzVXYwxMaw2ZNg4kl6gPuv4abI\r\n"
    "-----END CERTIFICATE-----\r\n";

} // namespace

// Copies the PEM text into `dst`; `size` = its length.  false when `dst` is null or too small.
bool copy_cloud_public_crt(uint8_t *dst, size_t cap, size_t &size)
{
  constexpr size_t n = sizeof(kPem) - 1;
  if (dst == nullptr || n > cap)
  {
    return false;
  }
  std::memcpy(dst, kPem, n);
  size = n;
  return true;
}

} // namespace grenton
