// This is a generated file! Please edit source .ksy file and use kaitai-struct-compiler to rebuild

#include "kaitai_intel_keym_v1.h"
#include "../kaitai/exceptions.h"
const std::set<kaitai_intel_keym_v1_t::structure_ids_t> kaitai_intel_keym_v1_t::_values_structure_ids_t{
    kaitai_intel_keym_v1_t::STRUCTURE_IDS_KEYM,
};
bool kaitai_intel_keym_v1_t::_is_defined_structure_ids_t(kaitai_intel_keym_v1_t::structure_ids_t v) {
    return kaitai_intel_keym_v1_t::_values_structure_ids_t.find(v) != kaitai_intel_keym_v1_t::_values_structure_ids_t.end();
}

kaitai_intel_keym_v1_t::kaitai_intel_keym_v1_t(kaitai::kstream* p__io, kaitai::kstruct* p__parent, kaitai_intel_keym_v1_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root ? p__root : this;
    m_km_hash = nullptr;
    m_key_signature = nullptr;
    _read();
}

void kaitai_intel_keym_v1_t::_read() {
    m_structure_id = static_cast<kaitai_intel_keym_v1_t::structure_ids_t>(m__io->read_u8le());
    if (!(m_structure_id == kaitai_intel_keym_v1_t::STRUCTURE_IDS_KEYM)) {
        throw kaitai::validation_not_equal_error<kaitai_intel_keym_v1_t::structure_ids_t>(kaitai_intel_keym_v1_t::STRUCTURE_IDS_KEYM, m_structure_id, m__io, std::string("/seq/0"));
    }
    m_version = m__io->read_u1();
    {
        uint8_t _ = m_version;
        if (!(_ < 32)) {
            throw kaitai::validation_expr_error<uint8_t>(m_version, m__io, std::string("/seq/1"));
        }
    }
    m_km_version = m__io->read_u1();
    m_km_svn = m__io->read_u1();
    m_km_id = m__io->read_u1();
    m_km_hash = std::unique_ptr<km_hash_t>(new km_hash_t(m__io, this, m__root));
    m_key_signature = std::unique_ptr<key_signature_t>(new key_signature_t(m__io, this, m__root));
}

kaitai_intel_keym_v1_t::~kaitai_intel_keym_v1_t() {
    _clean_up();
}

void kaitai_intel_keym_v1_t::_clean_up() {
}

kaitai_intel_keym_v1_t::key_signature_t::key_signature_t(kaitai::kstream* p__io, kaitai_intel_keym_v1_t* p__parent, kaitai_intel_keym_v1_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    m_public_key = nullptr;
    m_signature = nullptr;
    _read();
}

void kaitai_intel_keym_v1_t::key_signature_t::_read() {
    m_version = m__io->read_u1();
    m_key_id = m__io->read_u2le();
    m_public_key = std::unique_ptr<public_key_t>(new public_key_t(m__io, this, m__root));
    m_sig_scheme = m__io->read_u2le();
    m_signature = std::unique_ptr<signature_t>(new signature_t(m__io, this, m__root));
}

kaitai_intel_keym_v1_t::key_signature_t::~key_signature_t() {
    _clean_up();
}

void kaitai_intel_keym_v1_t::key_signature_t::_clean_up() {
}

kaitai_intel_keym_v1_t::km_hash_t::km_hash_t(kaitai::kstream* p__io, kaitai_intel_keym_v1_t* p__parent, kaitai_intel_keym_v1_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    _read();
}

void kaitai_intel_keym_v1_t::km_hash_t::_read() {
    m_hash_algorithm_id = m__io->read_u2le();
    m_len_hash = m__io->read_u2le();
    m_hash = m__io->read_bytes(len_hash());
}

kaitai_intel_keym_v1_t::km_hash_t::~km_hash_t() {
    _clean_up();
}

void kaitai_intel_keym_v1_t::km_hash_t::_clean_up() {
}

kaitai_intel_keym_v1_t::public_key_t::public_key_t(kaitai::kstream* p__io, kaitai_intel_keym_v1_t::key_signature_t* p__parent, kaitai_intel_keym_v1_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    _read();
}

void kaitai_intel_keym_v1_t::public_key_t::_read() {
    m_version = m__io->read_u1();
    m_size_bits = m__io->read_u2le();
    m_exponent = m__io->read_u4le();
    m_modulus = m__io->read_bytes(size_bits() / 8);
}

kaitai_intel_keym_v1_t::public_key_t::~public_key_t() {
    _clean_up();
}

void kaitai_intel_keym_v1_t::public_key_t::_clean_up() {
}

kaitai_intel_keym_v1_t::signature_t::signature_t(kaitai::kstream* p__io, kaitai_intel_keym_v1_t::key_signature_t* p__parent, kaitai_intel_keym_v1_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    _read();
}

void kaitai_intel_keym_v1_t::signature_t::_read() {
    m_version = m__io->read_u1();
    m_size_bits = m__io->read_u2le();
    m_hash_algorithm_id = m__io->read_u2le();
    m_signature = m__io->read_bytes(size_bits() / 8);
}

kaitai_intel_keym_v1_t::signature_t::~signature_t() {
    _clean_up();
}

void kaitai_intel_keym_v1_t::signature_t::_clean_up() {
}
