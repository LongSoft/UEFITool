/* utility_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Decompression stops at maxDecompressedSize, so a small malformed input can't make the parser allocate and
 scan hundreds of megabytes, while data below the limit still decompresses, whatever its ratio.

 The PEM texts of public keys are the ones OpenSSL wrote for keys it made, given here as Intel stores them.
 */

#include <cstring>
#include <vector>

#include "unit_tests.h"
#include "image_helpers.h"
#include "../../common/utility.h"
#include "../../common/third-party/zlib/zlib.h"

namespace {

// A zlib stream of this many zero bytes, compressed 1 MB at a time so the input is never in memory
static UByteArray zlibZeroes(const UINT32 megabytes)
{
    z_stream stream;
    memset(&stream, 0, sizeof(stream));
    REQUIRE(deflateInit(&stream, 9) == Z_OK);
    std::vector<Bytef> zeroes(1 << 20, 0), out(1 << 16);
    UByteArray result;
    for (UINT32 i = 0; i < megabytes; i++) {
        stream.next_in = zeroes.data();
        stream.avail_in = (uInt)zeroes.size();
        const int flush = i + 1 == megabytes ? Z_FINISH : Z_NO_FLUSH;
        do {
            stream.next_out = out.data();
            stream.avail_out = (uInt)out.size();
            deflate(&stream, flush);
            result += UByteArray(reinterpret_cast<const char*>(out.data()), (int)(out.size() - stream.avail_out));
        } while (stream.avail_out == 0);
    }
    deflateEnd(&stream);
    return result;
}

TEST_CASE("the decompressed size limit is 128 MB or 256 times the compressed size")
{
    CHECK(maxDecompressedSize(0) == 128ULL << 20);
    CHECK(maxDecompressedSize(1 << 19) == 128ULL << 20);
    CHECK(maxDecompressedSize(1 << 20) == 256ULL << 20);
    CHECK(maxDecompressedSize(0xFFFFFFFFULL) == 0xFFFFFFFFULL * 256);
}

TEST_CASE("zlib data within the limit decompresses, data beyond it does not")
{
    // 1 MB of zeroes compresses to about 1 KB, a ratio far above 256 but under 128 MB
    UByteArray output;
    CHECK(zlibDecompress(zlibZeroes(1), output) == U_SUCCESS);
    CHECK(output == UByteArray(1 << 20, '\0'));

    // Data behind the stream isn't part of it
    const UByteArray stream = zlibZeroes(1);
    UINT32 streamSize = 0;
    CHECK(zlibDecompress(stream + UByteArray(5, 'x'), output, &streamSize) == U_SUCCESS);
    CHECK(streamSize == (UINT32)stream.size());

    // 256 MB of zeroes compresses to about 256 KB, so it may decompress to 128 MB only. What was unpacked until
    // then is kept, which tells what the attempt has cost
    const UByteArray bomb = zlibZeroes(256);
    REQUIRE(maxDecompressedSize((UINT64)bomb.size()) < (256ULL << 20));
    CHECK(zlibDecompress(bomb, output) == U_ZLIB_DECOMPRESSION_FAILED);
    CHECK((UINT64)output.size() > maxDecompressedSize((UINT64)bomb.size()));
    CHECK((UINT64)output.size() <= maxDecompressedSize((UINT64)bomb.size()) + 0x1000);
}

// "XZ data of a firmware file " 4 times, as an XZ stream with a CRC32 check, as firmware has them, and with a
// CRC64 check, which no firmware known uses
static const UByteArray
    xzCrc32("\xFD\x37\x7A\x58\x5A\x00\x00\x01\x69\x22\xDE\x36\x02\x00\x21\x01\x00\x00\x00\x00\x37\x27\x97\xD6"
            "\xE0\x00\x6B\x00\x20\x5D\x00\x2C\x16\x80\x05\x41\x91\x71\xB2\x72\x8E\x77\x62\x30\xE6\xDA\x7D\xCE"
            "\xA1\x3F\x74\x62\x63\x4D\xD9\x94\xE2\xEF\x96\xD2\xE7\x00\x00\x00\xEE\x37\x2A\x5A\x00\x01\x38\x6C"
            "\xA3\x24\x1D\x73\x90\x42\x99\x0D\x01\x00\x00\x00\x00\x01\x59\x5A",
            88);
static const UByteArray
    xzCrc64("\xFD\x37\x7A\x58\x5A\x00\x00\x04\xE6\xD6\xB4\x46\x02\x00\x21\x01\x00\x00\x00\x00\x37\x27\x97\xD6"
            "\xE0\x00\x6B\x00\x20\x5D\x00\x2C\x16\x80\x05\x41\x91\x71\xB2\x72\x8E\x77\x62\x30\xE6\xDA\x7D\xCE"
            "\xA1\x3F\x74\x62\x63\x4D\xD9\x94\xE2\xEF\x96\xD2\xE7\x00\x00\x00\x43\x18\xE0\xFB\x4B\xC4\x64\xC8"
            "\x00\x01\x3C\x6C\xA7\xE1\x71\x17\x1F\xB6\xF3\x7D\x01\x00\x00\x00\x00\x04\x59\x5A",
            92);

TEST_CASE("An XZ stream with a CRC32 check decompresses, other and damaged streams do not")
{
    std::string text;
    for (int i = 0; i < 4; i++)
        text += "XZ data of a firmware file ";
    UByteArray output;
    CHECK(xzDecompress(xzCrc32, output) == U_SUCCESS);
    CHECK(output == UByteArray(text.data(), (int)text.size()));

    // The stream has to fill the data, whole and undamaged
    CHECK(xzDecompress(xzCrc32 + UByteArray(4, '\0'), output) == U_XZ_DECOMPRESSION_FAILED);
    CHECK(output.isEmpty());
    CHECK(xzDecompress(xzCrc32.left(xzCrc32.size() - 1), output) == U_XZ_DECOMPRESSION_FAILED);
    UByteArray damaged = xzCrc32;
    damaged[40] = (char)(damaged[40] ^ 1);
    CHECK(xzDecompress(damaged, output) == U_XZ_DECOMPRESSION_FAILED);
    CHECK(xzDecompress(UByteArray(), output) == U_XZ_DECOMPRESSION_FAILED);
    CHECK(xzDecompress(xzCrc64, output) == U_XZ_DECOMPRESSION_FAILED);
}

// Bytes from hex digits
static std::string bytes(const char* hex)
{
    std::string result;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2)
        result += (char)std::stoi(std::string(hex + i, 2), NULL, 16);
    return result;
}

static std::string pem(const UByteArray & a)
{
    return std::string(a.constData(), (size_t)a.size());
}

TEST_CASE("an RSA key as Intel stores it gives the PEM text OpenSSL writes for it")
{
    // 1024 bits with the exponent 17, as older ACMs have; the modulus's top bit is set
    const std::string modulus = bytes(
        "FFDB2D5D8AC8ECB822969A4F9BD039F3AA132CED79D42AB22A066F5F9666B0D27C1F9B5BE83BCDB5016F78ABE12382A30A63C27D"
        "509C96C0FA46BD5F56766007BE646E29FB7BD3688C1C1EB2026FC9041784339E06DD2EB3BB2DDE952FB0E8D4BDEE94B850BB31D1"
        "100B4C9271BCBE7A3E7F4234F2060E2E66F4E8B433A29898");
    CHECK(pem(rsaPublicKeyPem(modulus, 17))
          == "-----BEGIN PUBLIC KEY-----\n"
             "MIGdMA0GCSqGSIb3DQEBAQUAA4GLADCBhwKBgQCYmKIztOj0Zi4OBvI0Qn8+er68\n"
             "cZJMCxDRMbtQuJTuvdTosC+V3i27sy7dBp4zhBcEyW8Csh4cjGjTe/spbmS+B2B2\n"
             "Vl+9RvrAlpxQfcJjCqOCI+GreG8Btc076FubH3zSsGaWX28GKrIq1HntLBOq8znQ\n"
             "m0+aliK47MiKXS3b/wIBEQ==\n"
             "-----END PUBLIC KEY-----\n");
    CHECK(rsaPublicKeyPem(std::string(), 17).isEmpty());
}

TEST_CASE("ECC keys as Intel stores them give the PEM texts OpenSSL writes for P-256, P-384 and SM2")
{
    CHECK(pem(eccPublicKeyPem(bytes("C1F2EDEEBCDBD8C3F3BA11B2B34638838E245D34348F6C8FC71EAAEF442AF339"),
                              bytes("E3BD5FF7DDE713F48F1AD1DBC82FD3E928D50B3E9171F678720BEBBD6CBCCB99"), false))
          == "-----BEGIN PUBLIC KEY-----\n"
             "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEOfMqRO+qHsePbI80NF0kjoM4RrOy\n"
             "Ebrzw9jbvO7t8sGZy7xsvesLcnj2cZE+C9Uo6dMvyNvRGo/0E+fd91+94w==\n"
             "-----END PUBLIC KEY-----\n");
    CHECK(pem(eccPublicKeyPem(
              bytes("CC2462BCB2871DCA925407A6B9E0A14BF2662D23224A3AFDD42B7BE07045A589D58993E8DE734E36"
                    "4AEF95DA1958D630"),
              bytes("882024688A725383CF977D73C389607CEB2E83883937C7416D1D8BD23770CEE977D34EDFC2C68073"
                    "187CCAF1DA31DBBF"),
              false))
          == "-----BEGIN PUBLIC KEY-----\n"
             "MHYwEAYHKoZIzj0CAQYFK4EEACIDYgAEMNZYGdqV70o2TnPe6JOJ1YmlRXDgeyvU\n"
             "/TpKIiMtZvJLoeC5pgdUksodh7K8YiTMv9sx2vHKfBhzgMbC307Td+nOcDfSix1t\n"
             "Qcc3OYiDLut8YInDc32Xz4NTcopoJCCI\n"
             "-----END PUBLIC KEY-----\n");
    CHECK(pem(eccPublicKeyPem(bytes("9EF9801620F817F5E43838150D4714694CBF0E46359000A50E5E9C68BAEF4034"),
                              bytes("A73532ACAE50B227263C14E617847F52AC8495EE97419D7D6212C0295D82A451"), true))
          == "-----BEGIN PUBLIC KEY-----\n"
             "MFkwEwYHKoZIzj0CAQYIKoEcz1UBgi0DQgAENEDvumicXg6lAJA1Rg6/TGkURw0V\n"
             "ODjk9Rf4IBaA+Z5RpIJdKcASYn2dQZfulYSsUn+EF+YUPCYnslCurDI1pw==\n"
             "-----END PUBLIC KEY-----\n");

    // Coordinates of no supported curve, of different sizes, or of P-384 size with SM2 give no key
    CHECK(eccPublicKeyPem(std::string(66, '\x01'), std::string(66, '\x01'), false).isEmpty());
    CHECK(eccPublicKeyPem(std::string(32, '\x01'), std::string(48, '\x01'), false).isEmpty());
    CHECK(eccPublicKeyPem(std::string(48, '\x01'), std::string(48, '\x01'), true).isEmpty());
}

TEST_CASE("a big-endian number has its highest byte first")
{
    const UINT8 bytes[] = { 0x81, 0x02, 0x03, 0x04 };
    CHECK(bigEndian32(bytes) == 0x81020304UL);
}

TEST_CASE("Fletcher-32 gives the known sums, and counts a last byte alone as a word with a zero behind it")
{
    CHECK(fletcher32(UByteArray("abcdef")) == 0x56502D2A);
    CHECK(fletcher32(UByteArray("abcdefgh")) == 0xEBE19591);
    CHECK(fletcher32(UByteArray("abcde")) == 0xF04FC729);
    // The sums stay in 16 bits however long the data is
    const UByteArray odd(100001, '\xFF');
    CHECK(fletcher32(odd) == fletcher32(odd + UByteArray(1, '\0')));
}

TEST_CASE("A byte is a decimal number between two others, or not")
{
    CHECK(isBcd(0x12, 0x01, 0x12));
    CHECK(isBcd(0x00, 0x00, 0x99));
    CHECK_FALSE(isBcd(0x13, 0x01, 0x12));
    CHECK_FALSE(isBcd(0x00, 0x01, 0x12));
    CHECK_FALSE(isBcd(0x0A, 0x01, 0x12));
    CHECK_FALSE(isBcd(0xA0, 0x00, 0x99));
    CHECK(isBcdDate(0x31, 0x12, 0x1990, 0x1990, 0x2049));
    CHECK(isBcdDate(0x01, 0x01, 0x2049, 0x1990, 0x2049));
    CHECK_FALSE(isBcdDate(0x00, 0x01, 0x2020, 0x1990, 0x2049));
    CHECK_FALSE(isBcdDate(0x32, 0x01, 0x2020, 0x1990, 0x2049));
    CHECK_FALSE(isBcdDate(0x01, 0x13, 0x2020, 0x1990, 0x2049));
    CHECK_FALSE(isBcdDate(0x01, 0x01, 0x1989, 0x1990, 0x2049));
    CHECK_FALSE(isBcdDate(0x01, 0x01, 0x2050, 0x1990, 0x2049));
    CHECK_FALSE(isBcdDate(0x01, 0x01, 0x1A20, 0x1990, 0x2049));
    CHECK_FALSE(isBcdDate(0x01, 0x01, 0x201A, 0x1990, 0x2049));
}

TEST_CASE("Dates are shown with the year first, from plain numbers and from decimal digits")
{
    CHECK(str(dateText(2026, 12, 31)) == "2026-12-31");
    CHECK(str(dateText(987, 1, 2)) == "0987-01-02");
    CHECK(str(bcdDateText(0x2026, 0x12, 0x31)) == "2026-12-31");
    CHECK(str(bcdDateText(BCD_CENTURY | 0x07, 0x01, 0x02)) == "2007-01-02");
    CHECK(str(bcdDateText(0x20000101)) == "2000-01-01");
    CHECK(str(bcdDateText(0x20991231)) == "2099-12-31");
    const UINT32 noDates[] = { 0,          0x19991231, 0x21000101, 0x20261301,
                               0x20260132, 0x20260100, 0x202A0101, UINT32_MAX };
    for (const UINT32 date : noDates) {
        CAPTURE(date);
        CHECK(bcdDateText(date).isEmpty());
    }
}

TEST_CASE("characters that a file name can't hold everywhere become underscores")
{
    // A control character and DEL, in octal, which ends after three digits
    UString name("a/b:c\001d\177e ~f");
    fixFileName(name, false);
    CHECK(str(name) == "a_b_c_d_e ~f");
    fixFileName(name, true);
    CHECK(str(name) == "a_b_c_d_e_~f");

    // A letter of two bytes is one character of Qt's strings, and two of ours
    UString letter("\303\251");
    fixFileName(letter, false);
    CHECK(str(letter).find_first_not_of('_') == std::string::npos);
}

TEST_CASE("a file name doesn't end with a space or a period, which Windows takes off a folder's name")
{
    const char* const names[][2] = {
        { "0 My file ", "0 My file_" },
        { "0 FPDT .", "0 FPDT _" },
        { "0 a..", "0 a._" },
        { "0 a. b", "0 a. b" },
        { " ", "_" },
        { "", "_" },
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        CAPTURE(i);
        UString name(names[i][0]);
        fixFileName(name, false);
        CHECK(str(name) == names[i][1]);
    }
}

TEST_CASE("a file name out of an image is cut to what file systems take")
{
    UString name((std::string(179, 'a') + " " + std::string(200, 'b')).c_str());
    fixFileName(name, false);
    CHECK(str(name) == std::string(179, 'a') + "_");
    UString whole(std::string(180, 'a').c_str());
    fixFileName(whole, false);
    CHECK(str(whole) == std::string(180, 'a'));
}

TEST_CASE("control characters in a text from the image become question marks, and letters stay")
{
    const std::string text = "a\r\n\t\x1B[2J\x7F \xC2\x9B\xC2\xA9\xD0\x9B\xE2\x82\x9B";
    CHECK(uToUtf8(inOneLine(uFromUtf8(text))) == "a????[2J? ?\xC2\xA9\xD0\x9B\xE2\x82\x9B");
}

TEST_CASE("characters that nobody sees in a text from the image become question marks")
{
    // They turn the direction of a text, have no width, or are a mark of the byte order
    const std::string text = "a\xE2\x80\xAE"
                             "b\xE2\x80\x8B"
                             "c\xEF\xBB\xBF"
                             "d\xC2\xAD";
    CHECK(uToUtf8(inOneLine(uFromUtf8(text))) == "a?b?c?d?");
}

TEST_CASE("a field is zeroed in a copy of the data, and only where the data holds all of it")
{
    const UByteArray data("\x01\x02\x03\x04", 4);
    CHECK(withZeroedField(data, 1, 2) == UByteArray("\x01\x00\x00\x04", 4));
    CHECK(withZeroedField(data, 0, 4) == UByteArray("\x00\x00\x00\x00", 4));
    CHECK(withZeroedField(data, 3, 2) == data);
    CHECK(withZeroedField(data, 0xFFFFFFFF, 1) == data);
    CHECK(withZeroedField(UByteArray(), 0, 4).isEmpty());
    CHECK(data == UByteArray("\x01\x02\x03\x04", 4));
}

TEST_CASE("only a text that holds a whole GUID is read as one")
{
    EFI_GUID guid = { };
    REQUIRE(ustringToGuid(UString("8C8CE578-8A3D-4F1C-9935-896185C32DD3"), guid));
    CHECK(str(guidToUString(guid, false)) == "8C8CE578-8A3D-4F1C-9935-896185C32DD3");

    // A text without all its numbers leaves the GUID as it was
    const char* incomplete[] = { "", " ", "name", "8C8CE578", "8C8CE578-8A3D-4F1C-9935-896185C32D" };
    for (const char* text : incomplete) {
        CAPTURE(std::string(text));
        CHECK_FALSE(ustringToGuid(UString(text), guid));
        CHECK(str(guidToUString(guid, false)) == "8C8CE578-8A3D-4F1C-9935-896185C32DD3");
    }
}

TEST_CASE("The text of a field ends at the first byte that isn't printable, and has no spaces at its end")
{
    CHECK(str(fieldText("ABCD", 4)) == "ABCD");
    CHECK(str(fieldText(" A B  \0C", 8)) == " A B");
    CHECK(str(fieldText("AB\xFF\xFF", 4)) == "AB");
    CHECK(str(fieldText("    ", 4)) == "");
}

TEST_CASE("Bytes of one value are counted only as far as the data goes")
{
    const UByteArray data = toBytes(std::string("\x01\xFF\xFF\xFF", 4));
    const ByteReader reader(data);
    CHECK(isFilledWith(reader, 1, 3, ERASED_BYTE));
    CHECK_FALSE(isFilledWith(reader, 0, 4, ERASED_BYTE));
    CHECK_FALSE(isFilledWith(reader, 1, 3, 0));
    CHECK_FALSE(isFilledWith(reader, 2, 3, ERASED_BYTE));
}

}
