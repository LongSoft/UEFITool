// This is a generated file! Please edit source .ksy file and use kaitai-struct-compiler to rebuild

#include "kaitai_edk2_ftw.h"

kaitai_edk2_ftw_t::kaitai_edk2_ftw_t(kaitai::kstream* p__io, kaitai::kstruct* p__parent, kaitai_edk2_ftw_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root ? p__root : this;
    f_len_ftw_store_header_32 = false;
    f_len_ftw_store_header_64 = false;
    _read();
}

void kaitai_edk2_ftw_t::_read() {
    m_signature = m__io->read_bytes(16);
    m_crc = m__io->read_u4le();
    m_state = m__io->read_u1();
    m_reserved = m__io->read_bytes(3);
    m_len_write_queue_32 = m__io->read_u4le();
    n_len_write_queue_64 = true;
    if (kaitai::kstream::mod(len_write_queue_32(), 16) == 0) {
        n_len_write_queue_64 = false;
        m_len_write_queue_64 = m__io->read_u4le();
    }
    m_write_queue = m__io->read_bytes_full();
}

kaitai_edk2_ftw_t::~kaitai_edk2_ftw_t() {
    _clean_up();
}

void kaitai_edk2_ftw_t::_clean_up() {
    if (!n_len_write_queue_64) {
    }
}

int8_t kaitai_edk2_ftw_t::len_ftw_store_header_32() {
    if (f_len_ftw_store_header_32)
        return m_len_ftw_store_header_32;
    f_len_ftw_store_header_32 = true;
    m_len_ftw_store_header_32 = 28;
    return m_len_ftw_store_header_32;
}

int8_t kaitai_edk2_ftw_t::len_ftw_store_header_64() {
    if (f_len_ftw_store_header_64)
        return m_len_ftw_store_header_64;
    f_len_ftw_store_header_64 = true;
    m_len_ftw_store_header_64 = 32;
    return m_len_ftw_store_header_64;
}
