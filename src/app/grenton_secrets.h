#pragma once

// Grenton data of the panel, kept IN the repository (operator decision 2026-10-13): copy this file as
// src/app/grenton_secrets.h, fill it and commit it.  Wi-Fi and the admin password come only from the settings at run
// time (Z-931).  Without this file the firmware still builds: the Grenton integration does not start
// and every telnet port 24 login is refused.
//
// Grenton factory constants (docs/grenton.md, D-12): three 16-byte arrays from Object Manager.  They are not
// typed by hand; the block between the markers is written by:
//   node tools/grenton-sim/extract-constants.js <OM>/plugins/com.grenton.om_<version>.jar

// >>> grenton-factory (generowane: tools/grenton-sim/extract-constants.js)
// Source: com.grenton.om_1.13.1.262202.jar, class com.grenton.om.m. Never copy into code, docs or logs.
// cP: klucz AES discovery (aes_key_Grenton)
#define SECRET_GRENTON_FACTORY_KEY {0x85, 0xde, 0x52, 0x1e, 0x9c, 0x65, 0xd0, 0xde, \
    0x7e, 0x58, 0x45, 0xd3, 0x5e, 0x53, 0xd0, 0x9b}
// cQ: IV AES discovery (aes_iv_Grenton)
#define SECRET_GRENTON_FACTORY_IV {0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, 0x00, \
    0x04, 0x02, 0x09, 0x03, 0x04, 0x01, 0x05, 0x07}
// cR: baza klucza prywatnego (key_init, mix z Secret Key)
#define SECRET_GRENTON_FACTORY_MIX {0xb9, 0xaf, 0xe3, 0x87, 0xf9, 0x19, 0xa3, 0xd3, \
    0xa0, 0xd7, 0x9a, 0xde, 0x8e, 0x11, 0xa1, 0x16}
// <<< grenton-factory

// magic text for telnet sessions as set in grenton firmware
#define SECRET_TELNET_SHELL_LOGIN "admin"
#define SECRET_TELNET_SHELL_PASSWORD "abrakadabra"
