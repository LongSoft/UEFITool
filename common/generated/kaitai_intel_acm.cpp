// This is a generated file! Please edit source .ksy file and use kaitai-struct-compiler to rebuild

#include "kaitai_intel_acm.h"
#include "../kaitai/exceptions.h"
const std::set<kaitai_intel_acm_t::known_header_version_t> kaitai_intel_acm_t::_values_known_header_version_t{
    kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V0_0,
    kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V3_0,
    kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V4_0,
    kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V5_4,
};
bool kaitai_intel_acm_t::_is_defined_known_header_version_t(kaitai_intel_acm_t::known_header_version_t v) {
    return kaitai_intel_acm_t::_values_known_header_version_t.find(v) != kaitai_intel_acm_t::_values_known_header_version_t.end();
}
const std::set<kaitai_intel_acm_t::module_subtype_t> kaitai_intel_acm_t::_values_module_subtype_t{
    kaitai_intel_acm_t::MODULE_SUBTYPE_TXT,
    kaitai_intel_acm_t::MODULE_SUBTYPE_STARTUP,
    kaitai_intel_acm_t::MODULE_SUBTYPE_BOOT_GUARD,
};
bool kaitai_intel_acm_t::_is_defined_module_subtype_t(kaitai_intel_acm_t::module_subtype_t v) {
    return kaitai_intel_acm_t::_values_module_subtype_t.find(v) != kaitai_intel_acm_t::_values_module_subtype_t.end();
}

kaitai_intel_acm_t::kaitai_intel_acm_t(kaitai::kstream* p__io, kaitai::kstruct* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root ? p__root : this;
    m_header = nullptr;
    m_body = nullptr;
    m__io__raw_body = nullptr;
    f_body_offset = false;
    _read();
}

void kaitai_intel_acm_t::_read() {
    m_header = std::unique_ptr<header_t>(new header_t(m__io, this, m__root));
    m__raw_body = m__io->read_bytes(4 * ((header()->module_size() - header()->header_size()) - header()->scratch_space_size()));
    m__io__raw_body = std::unique_ptr<kaitai::kstream>(new kaitai::kstream(m__raw_body));
    m_body = std::unique_ptr<body_t>(new body_t(m__io__raw_body.get(), this, m__root));
}

kaitai_intel_acm_t::~kaitai_intel_acm_t() {
    _clean_up();
}

void kaitai_intel_acm_t::_clean_up() {
}

kaitai_intel_acm_t::body_t::body_t(kaitai::kstream* p__io, kaitai_intel_acm_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    m_info = nullptr;
    f_has_info = false;
    _read();
}

void kaitai_intel_acm_t::body_t::_read() {
    n_info = true;
    if (_io()->size() >= 48) {
        n_info = false;
        m_info = std::unique_ptr<info_table_t>(new info_table_t(m__io, this, m__root));
    }
}

kaitai_intel_acm_t::body_t::~body_t() {
    _clean_up();
}

void kaitai_intel_acm_t::body_t::_clean_up() {
    if (!n_info) {
    }
}

bool kaitai_intel_acm_t::body_t::has_info() {
    if (f_has_info)
        return m_has_info;
    f_has_info = true;
    m_has_info =  ((_io()->size() >= 48) && (info()->uuid() == std::string("\xAA\x3A\xC0\x7F\xA7\x46\xDB\x18\x2E\xAC\x69\x8F\x8D\x41\x7F\x5A", 16))) ;
    return m_has_info;
}

kaitai_intel_acm_t::chipset_id_t::chipset_id_t(kaitai::kstream* p__io, kaitai_intel_acm_t::chipset_id_list_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    _read();
}

void kaitai_intel_acm_t::chipset_id_t::_read() {
    m_flags = m__io->read_u4le();
    m_vendor_id = m__io->read_u2le();
    m_device_id = m__io->read_u2le();
    m_revision_id = m__io->read_u2le();
    m_reserved = m__io->read_bytes(6);
}

kaitai_intel_acm_t::chipset_id_t::~chipset_id_t() {
    _clean_up();
}

void kaitai_intel_acm_t::chipset_id_t::_clean_up() {
}

kaitai_intel_acm_t::chipset_id_list_t::chipset_id_list_t(kaitai::kstream* p__io, kaitai_intel_acm_t::info_table_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    m_chipset_ids = nullptr;
    _read();
}

void kaitai_intel_acm_t::chipset_id_list_t::_read() {
    m_count = m__io->read_u4le();
    m_chipset_ids = std::unique_ptr<std::vector<std::unique_ptr<chipset_id_t>>>(new std::vector<std::unique_ptr<chipset_id_t>>());
    const int l_chipset_ids = count();
    for (int i = 0; i < l_chipset_ids; i++) {
        m_chipset_ids->push_back(std::unique_ptr<chipset_id_t>(new chipset_id_t(m__io, this, m__root)));
    }
}

kaitai_intel_acm_t::chipset_id_list_t::~chipset_id_list_t() {
    _clean_up();
}

void kaitai_intel_acm_t::chipset_id_list_t::_clean_up() {
}

kaitai_intel_acm_t::header_t::header_t(kaitai::kstream* p__io, kaitai_intel_acm_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    m_xmss_public_key = nullptr;
    m_xmss_signature = nullptr;
    f_fields_size = false;
    f_has_xmss = false;
    _read();
}

void kaitai_intel_acm_t::header_t::_read() {
    m_module_type = m__io->read_u2le();
    if (!(m_module_type == 2)) {
        throw kaitai::validation_not_equal_error<uint16_t>(2, m_module_type, m__io, std::string("/types/header/seq/0"));
    }
    m_module_subtype = static_cast<kaitai_intel_acm_t::module_subtype_t>(m__io->read_u2le());
    m_header_size = m__io->read_u4le();
    m_header_version = m__io->read_u4le();
    m_chipset_id = m__io->read_u2le();
    m_flags = m__io->read_u2le();
    m_module_vendor = m__io->read_u4le();
    if (!(m_module_vendor == 32902)) {
        throw kaitai::validation_not_equal_error<uint32_t>(32902, m_module_vendor, m__io, std::string("/types/header/seq/6"));
    }
    m_date_day = m__io->read_u1();
    m_date_month = m__io->read_u1();
    m_date_year = m__io->read_u2le();
    m_module_size = m__io->read_u4le();
    m_acm_svn = m__io->read_u2le();
    m_se_svn = m__io->read_u2le();
    m_code_control_flags = m__io->read_u4le();
    m_error_entry_point = m__io->read_u4le();
    m_gdt_max = m__io->read_u4le();
    m_gdt_base = m__io->read_u4le();
    m_segment_sel = m__io->read_u4le();
    m_entry_point = m__io->read_u4le();
    m_reserved = m__io->read_bytes(64);
    m_key_size = m__io->read_u4le();
    m_scratch_space_size = m__io->read_u4le();
    m_rsa_public_key = m__io->read_bytes(4 * key_size());
    n_rsa_exponent = true;
    if (header_version() == 0) {
        n_rsa_exponent = false;
        m_rsa_exponent = m__io->read_u4le();
    }
    m_rsa_signature = m__io->read_bytes(4 * key_size());
    n_xmss_public_key = true;
    if (has_xmss()) {
        n_xmss_public_key = false;
        m_xmss_public_key = std::unique_ptr<xmss_public_key_t>(new xmss_public_key_t(m__io, this, m__root));
    }
    n_xmss_signature = true;
    if (has_xmss()) {
        n_xmss_signature = false;
        m_xmss_signature = std::unique_ptr<xmss_signature_t>(new xmss_signature_t(m__io, this, m__root));
    }
    m_extension = m__io->read_bytes(((4 * header_size() > fields_size()) ? (4 * header_size() - fields_size()) : (0)));
    m_scratch_space = m__io->read_bytes(4 * scratch_space_size());
}

kaitai_intel_acm_t::header_t::~header_t() {
    _clean_up();
}

void kaitai_intel_acm_t::header_t::_clean_up() {
    if (!n_rsa_exponent) {
    }
    if (!n_xmss_public_key) {
    }
    if (!n_xmss_signature) {
    }
}

uint32_t kaitai_intel_acm_t::header_t::fields_size() {
    if (f_fields_size)
        return m_fields_size;
    f_fields_size = true;
    m_fields_size = static_cast<uint32_t>(((128 + 8 * key_size()) + ((header_version() == 0) ? (4) : (0))) + ((has_xmss()) ? (2756) : (0)));
    return m_fields_size;
}

bool kaitai_intel_acm_t::header_t::has_xmss() {
    if (f_has_xmss)
        return m_has_xmss;
    f_has_xmss = true;
    m_has_xmss =  (( ((header_version() == 262144) || (header_version() == 327684)) ) && (4 * header_size() >= (128 + 8 * key_size()) + 2756)) ;
    return m_has_xmss;
}

kaitai_intel_acm_t::info_table_t::info_table_t(kaitai::kstream* p__io, kaitai_intel_acm_t::body_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    m_chipset_id_list = nullptr;
    m_processor_id_list = nullptr;
    m_tpm_info_list = nullptr;
    f_chipset_id_list = false;
    f_processor_id_list = false;
    f_tpm_info_list = false;
    _read();
}

void kaitai_intel_acm_t::info_table_t::_read() {
    m_uuid = m__io->read_bytes(16);
    m_chipset_acm_type = m__io->read_u1();
    m_version = m__io->read_u1();
    m_length = m__io->read_u2le();
    m_chipset_id_list_offset = m__io->read_u4le();
    m_os_sinit_data_version = m__io->read_u4le();
    m_min_mle_header_version = m__io->read_u4le();
    m_capabilities = m__io->read_u4le();
    m_acm_version = m__io->read_u1();
    m_acm_revision = m__io->read_bytes(3);
    n_processor_id_list_offset = true;
    if (version() >= 4) {
        n_processor_id_list_offset = false;
        m_processor_id_list_offset = m__io->read_u4le();
    }
    n_tpm_info_list_offset = true;
    if (version() >= 5) {
        n_tpm_info_list_offset = false;
        m_tpm_info_list_offset = m__io->read_u4le();
    }
}

kaitai_intel_acm_t::info_table_t::~info_table_t() {
    _clean_up();
}

void kaitai_intel_acm_t::info_table_t::_clean_up() {
    if (!n_processor_id_list_offset) {
    }
    if (!n_tpm_info_list_offset) {
    }
    if (f_chipset_id_list && !n_chipset_id_list) {
    }
    if (f_processor_id_list && !n_processor_id_list) {
    }
    if (f_tpm_info_list && !n_tpm_info_list) {
    }
}

kaitai_intel_acm_t::chipset_id_list_t* kaitai_intel_acm_t::info_table_t::chipset_id_list() {
    if (f_chipset_id_list)
        return m_chipset_id_list.get();
    f_chipset_id_list = true;
    n_chipset_id_list = true;
    if ( ((chipset_id_list_offset() >= _root()->body_offset()) && (chipset_id_list_offset() - _root()->body_offset() <= _io()->size() - 4)) ) {
        n_chipset_id_list = false;
        std::streampos _pos = m__io->pos();
        m__io->seek(chipset_id_list_offset() - _root()->body_offset());
        m_chipset_id_list = std::unique_ptr<chipset_id_list_t>(new chipset_id_list_t(m__io, this, m__root));
        m__io->seek(_pos);
    }
    return m_chipset_id_list.get();
}

kaitai_intel_acm_t::processor_id_list_t* kaitai_intel_acm_t::info_table_t::processor_id_list() {
    if (f_processor_id_list)
        return m_processor_id_list.get();
    f_processor_id_list = true;
    n_processor_id_list = true;
    if ( ((version() >= 4) && (processor_id_list_offset() >= _root()->body_offset()) && (processor_id_list_offset() - _root()->body_offset() <= _io()->size() - 4)) ) {
        n_processor_id_list = false;
        std::streampos _pos = m__io->pos();
        m__io->seek(processor_id_list_offset() - _root()->body_offset());
        m_processor_id_list = std::unique_ptr<processor_id_list_t>(new processor_id_list_t(m__io, this, m__root));
        m__io->seek(_pos);
    }
    return m_processor_id_list.get();
}

kaitai_intel_acm_t::tpm_info_list_t* kaitai_intel_acm_t::info_table_t::tpm_info_list() {
    if (f_tpm_info_list)
        return m_tpm_info_list.get();
    f_tpm_info_list = true;
    n_tpm_info_list = true;
    if ( ((version() >= 5) && (tpm_info_list_offset() >= _root()->body_offset()) && (tpm_info_list_offset() - _root()->body_offset() <= _io()->size() - 6)) ) {
        n_tpm_info_list = false;
        std::streampos _pos = m__io->pos();
        m__io->seek(tpm_info_list_offset() - _root()->body_offset());
        m_tpm_info_list = std::unique_ptr<tpm_info_list_t>(new tpm_info_list_t(m__io, this, m__root));
        m__io->seek(_pos);
    }
    return m_tpm_info_list.get();
}

kaitai_intel_acm_t::processor_id_t::processor_id_t(kaitai::kstream* p__io, kaitai_intel_acm_t::processor_id_list_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    _read();
}

void kaitai_intel_acm_t::processor_id_t::_read() {
    m_fms = m__io->read_u4le();
    m_fms_mask = m__io->read_u4le();
    m_platform_id = m__io->read_u8le();
    m_platform_mask = m__io->read_u8le();
}

kaitai_intel_acm_t::processor_id_t::~processor_id_t() {
    _clean_up();
}

void kaitai_intel_acm_t::processor_id_t::_clean_up() {
}

kaitai_intel_acm_t::processor_id_list_t::processor_id_list_t(kaitai::kstream* p__io, kaitai_intel_acm_t::info_table_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    m_processor_ids = nullptr;
    _read();
}

void kaitai_intel_acm_t::processor_id_list_t::_read() {
    m_count = m__io->read_u4le();
    m_processor_ids = std::unique_ptr<std::vector<std::unique_ptr<processor_id_t>>>(new std::vector<std::unique_ptr<processor_id_t>>());
    const int l_processor_ids = count();
    for (int i = 0; i < l_processor_ids; i++) {
        m_processor_ids->push_back(std::unique_ptr<processor_id_t>(new processor_id_t(m__io, this, m__root)));
    }
}

kaitai_intel_acm_t::processor_id_list_t::~processor_id_list_t() {
    _clean_up();
}

void kaitai_intel_acm_t::processor_id_list_t::_clean_up() {
}

kaitai_intel_acm_t::tpm_info_list_t::tpm_info_list_t(kaitai::kstream* p__io, kaitai_intel_acm_t::info_table_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    m_algorithms = nullptr;
    _read();
}

void kaitai_intel_acm_t::tpm_info_list_t::_read() {
    m_capabilities = m__io->read_u4le();
    m_count = m__io->read_u2le();
    m_algorithms = std::unique_ptr<std::vector<uint16_t>>(new std::vector<uint16_t>());
    const int l_algorithms = count();
    for (int i = 0; i < l_algorithms; i++) {
        m_algorithms->push_back(std::move(m__io->read_u2le()));
    }
}

kaitai_intel_acm_t::tpm_info_list_t::~tpm_info_list_t() {
    _clean_up();
}

void kaitai_intel_acm_t::tpm_info_list_t::_clean_up() {
}

kaitai_intel_acm_t::xmss_public_key_t::xmss_public_key_t(kaitai::kstream* p__io, kaitai_intel_acm_t::header_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    _read();
}

void kaitai_intel_acm_t::xmss_public_key_t::_read() {
    m_root = m__io->read_bytes(32);
    m_seed = m__io->read_bytes(32);
}

kaitai_intel_acm_t::xmss_public_key_t::~xmss_public_key_t() {
    _clean_up();
}

void kaitai_intel_acm_t::xmss_public_key_t::_clean_up() {
}

kaitai_intel_acm_t::xmss_signature_t::xmss_signature_t(kaitai::kstream* p__io, kaitai_intel_acm_t::header_t* p__parent, kaitai_intel_acm_t* p__root) : kaitai::kstruct(p__io) {
    m__parent = p__parent;
    m__root = p__root;
    _read();
}

void kaitai_intel_acm_t::xmss_signature_t::_read() {
    m_index = m__io->read_u4le();
    m_randomizer = m__io->read_bytes(32);
    m_wots_signature = m__io->read_bytes(67 * 32);
    m_authentication_path = m__io->read_bytes(16 * 32);
}

kaitai_intel_acm_t::xmss_signature_t::~xmss_signature_t() {
    _clean_up();
}

void kaitai_intel_acm_t::xmss_signature_t::_clean_up() {
}

uint32_t kaitai_intel_acm_t::body_offset() {
    if (f_body_offset)
        return m_body_offset;
    f_body_offset = true;
    m_body_offset = static_cast<uint32_t>(4 * (header()->header_size() + header()->scratch_space_size()));
    return m_body_offset;
}
