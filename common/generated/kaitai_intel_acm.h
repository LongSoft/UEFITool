#pragma once

// This is a generated file! Please edit source .ksy file and use kaitai-struct-compiler to rebuild

class kaitai_intel_acm_t;

#include "../kaitai/kaitaistruct.h"
#include <stdint.h>
#include <memory>
#include <set>
#include <vector>

#if KAITAI_STRUCT_VERSION < 11000L
#error "Incompatible Kaitai Struct C++/STL API: version 0.11 or later is required"
#endif

class kaitai_intel_acm_t : public kaitai::kstruct {

public:
    class body_t;
    class chipset_id_t;
    class chipset_id_list_t;
    class header_t;
    class info_table_t;
    class processor_id_t;
    class processor_id_list_t;
    class tpm_info_list_t;
    class xmss_public_key_t;
    class xmss_signature_t;

    enum known_header_version_t {
        KNOWN_HEADER_VERSION_V0_0 = 0,
        KNOWN_HEADER_VERSION_V3_0 = 196608,
        KNOWN_HEADER_VERSION_V4_0 = 262144,
        KNOWN_HEADER_VERSION_V5_4 = 327684
    };
    static bool _is_defined_known_header_version_t(known_header_version_t v);

private:
    static const std::set<known_header_version_t> _values_known_header_version_t;

public:

    enum module_subtype_t : uint16_t {
        MODULE_SUBTYPE_TXT = 0,
        MODULE_SUBTYPE_STARTUP = 1,
        MODULE_SUBTYPE_BOOT_GUARD = 3
    };
    static bool _is_defined_module_subtype_t(module_subtype_t v);

private:
    static const std::set<module_subtype_t> _values_module_subtype_t;

public:

    kaitai_intel_acm_t(kaitai::kstream* p__io, kaitai::kstruct* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

private:
    void _read();
    void _clean_up();

public:
    ~kaitai_intel_acm_t();

    class body_t : public kaitai::kstruct {

    public:

        body_t(kaitai::kstream* p__io, kaitai_intel_acm_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~body_t();

    private:
        bool f_has_info;
        bool m_has_info;

    public:

        /**
         * the information table is the start of the body, older Boot Guard ACMs have none
         */
        bool has_info();

    private:
        std::unique_ptr<info_table_t> m_info;
        bool n_info;

    public:
        bool _is_null_info() { info(); return n_info; };

    private:
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t* m__parent;

    public:
        info_table_t* info() const { return m_info.get(); }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t* _parent() const { return m__parent; }
    };

    class chipset_id_t : public kaitai::kstruct {

    public:

        chipset_id_t(kaitai::kstream* p__io, kaitai_intel_acm_t::chipset_id_list_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~chipset_id_t();

    private:
        uint32_t m_flags;
        uint16_t m_vendor_id;
        uint16_t m_device_id;
        uint16_t m_revision_id;
        std::string m_reserved;
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t::chipset_id_list_t* m__parent;

    public:
        uint32_t flags() const { return m_flags; }
        uint16_t vendor_id() const { return m_vendor_id; }
        uint16_t device_id() const { return m_device_id; }
        uint16_t revision_id() const { return m_revision_id; }
        std::string reserved() const { return m_reserved; }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t::chipset_id_list_t* _parent() const { return m__parent; }
    };

    class chipset_id_list_t : public kaitai::kstruct {

    public:

        chipset_id_list_t(kaitai::kstream* p__io, kaitai_intel_acm_t::info_table_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~chipset_id_list_t();

    private:
        uint32_t m_count;
        std::unique_ptr<std::vector<std::unique_ptr<chipset_id_t>>> m_chipset_ids;
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t::info_table_t* m__parent;

    public:
        uint32_t count() const { return m_count; }
        std::vector<std::unique_ptr<chipset_id_t>>* chipset_ids() const { return m_chipset_ids.get(); }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t::info_table_t* _parent() const { return m__parent; }
    };

    class header_t : public kaitai::kstruct {

    public:

        header_t(kaitai::kstream* p__io, kaitai_intel_acm_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~header_t();

    private:
        bool f_fields_size;
        uint32_t m_fields_size;

    public:

        /**
         * the fixed fields, the RSA key and signature, the exponent of version 0 and the XMSS fields
         */
        uint32_t fields_size();

    private:
        bool f_has_xmss;
        bool m_has_xmss;

    public:

        /**
         * header versions 4.0 and 5.4 add an XMSS public key and signature after the RSA signature
         */
        bool has_xmss();

    private:
        uint16_t m_module_type;
        module_subtype_t m_module_subtype;
        uint32_t m_header_size;
        uint32_t m_header_version;
        uint16_t m_chipset_id;
        uint16_t m_flags;
        uint32_t m_module_vendor;
        uint8_t m_date_day;
        uint8_t m_date_month;
        uint16_t m_date_year;
        uint32_t m_module_size;
        uint16_t m_acm_svn;
        uint16_t m_se_svn;
        uint32_t m_code_control_flags;
        uint32_t m_error_entry_point;
        uint32_t m_gdt_max;
        uint32_t m_gdt_base;
        uint32_t m_segment_sel;
        uint32_t m_entry_point;
        std::string m_reserved;
        uint32_t m_key_size;
        uint32_t m_scratch_space_size;
        std::string m_rsa_public_key;
        uint32_t m_rsa_exponent;
        bool n_rsa_exponent;

    public:
        bool _is_null_rsa_exponent() { rsa_exponent(); return n_rsa_exponent; };

    private:
        std::string m_rsa_signature;
        std::unique_ptr<xmss_public_key_t> m_xmss_public_key;
        bool n_xmss_public_key;

    public:
        bool _is_null_xmss_public_key() { xmss_public_key(); return n_xmss_public_key; };

    private:
        std::unique_ptr<xmss_signature_t> m_xmss_signature;
        bool n_xmss_signature;

    public:
        bool _is_null_xmss_signature() { xmss_signature(); return n_xmss_signature; };

    private:
        std::string m_extension;
        std::string m_scratch_space;
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t* m__parent;

    public:
        uint16_t module_type() const { return m_module_type; }
        module_subtype_t module_subtype() const { return m_module_subtype; }

        /**
         * counted in 4 byte increments
         */
        uint32_t header_size() const { return m_header_size; }
        uint32_t header_version() const { return m_header_version; }
        uint16_t chipset_id() const { return m_chipset_id; }
        uint16_t flags() const { return m_flags; }
        uint32_t module_vendor() const { return m_module_vendor; }

        /**
         * BCD
         */
        uint8_t date_day() const { return m_date_day; }

        /**
         * BCD
         */
        uint8_t date_month() const { return m_date_month; }

        /**
         * BCD
         */
        uint16_t date_year() const { return m_date_year; }

        /**
         * counted in 4 byte increments
         */
        uint32_t module_size() const { return m_module_size; }
        uint16_t acm_svn() const { return m_acm_svn; }
        uint16_t se_svn() const { return m_se_svn; }
        uint32_t code_control_flags() const { return m_code_control_flags; }
        uint32_t error_entry_point() const { return m_error_entry_point; }
        uint32_t gdt_max() const { return m_gdt_max; }
        uint32_t gdt_base() const { return m_gdt_base; }
        uint32_t segment_sel() const { return m_segment_sel; }
        uint32_t entry_point() const { return m_entry_point; }
        std::string reserved() const { return m_reserved; }

        /**
         * counted in 4 byte increments
         */
        uint32_t key_size() const { return m_key_size; }

        /**
         * counted in 4 byte increments
         */
        uint32_t scratch_space_size() const { return m_scratch_space_size; }
        std::string rsa_public_key() const { return m_rsa_public_key; }
        uint32_t rsa_exponent() const { return m_rsa_exponent; }
        std::string rsa_signature() const { return m_rsa_signature; }
        xmss_public_key_t* xmss_public_key() const { return m_xmss_public_key.get(); }
        xmss_signature_t* xmss_signature() const { return m_xmss_signature.get(); }

        /**
         * header versions 4.0 and 5.4 end with 60 reserved bytes, header_size covers them
         */
        std::string extension() const { return m_extension; }
        std::string scratch_space() const { return m_scratch_space; }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t* _parent() const { return m__parent; }
    };

    class info_table_t : public kaitai::kstruct {

    public:

        info_table_t(kaitai::kstream* p__io, kaitai_intel_acm_t::body_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~info_table_t();

    private:
        bool f_chipset_id_list;
        std::unique_ptr<chipset_id_list_t> m_chipset_id_list;
        bool n_chipset_id_list;

    public:
        bool _is_null_chipset_id_list() { chipset_id_list(); return n_chipset_id_list; };

    private:

    public:
        chipset_id_list_t* chipset_id_list();

    private:
        bool f_processor_id_list;
        std::unique_ptr<processor_id_list_t> m_processor_id_list;
        bool n_processor_id_list;

    public:
        bool _is_null_processor_id_list() { processor_id_list(); return n_processor_id_list; };

    private:

    public:
        processor_id_list_t* processor_id_list();

    private:
        bool f_tpm_info_list;
        std::unique_ptr<tpm_info_list_t> m_tpm_info_list;
        bool n_tpm_info_list;

    public:
        bool _is_null_tpm_info_list() { tpm_info_list(); return n_tpm_info_list; };

    private:

    public:
        tpm_info_list_t* tpm_info_list();

    private:
        std::string m_uuid;
        uint8_t m_chipset_acm_type;
        uint8_t m_version;
        uint16_t m_length;
        uint32_t m_chipset_id_list_offset;
        uint32_t m_os_sinit_data_version;
        uint32_t m_min_mle_header_version;
        uint32_t m_capabilities;
        uint8_t m_acm_version;
        std::string m_acm_revision;
        uint32_t m_processor_id_list_offset;
        bool n_processor_id_list_offset;

    public:
        bool _is_null_processor_id_list_offset() { processor_id_list_offset(); return n_processor_id_list_offset; };

    private:
        uint32_t m_tpm_info_list_offset;
        bool n_tpm_info_list_offset;

    public:
        bool _is_null_tpm_info_list_offset() { tpm_info_list_offset(); return n_tpm_info_list_offset; };

    private:
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t::body_t* m__parent;

    public:
        std::string uuid() const { return m_uuid; }
        uint8_t chipset_acm_type() const { return m_chipset_acm_type; }
        uint8_t version() const { return m_version; }
        uint16_t length() const { return m_length; }
        uint32_t chipset_id_list_offset() const { return m_chipset_id_list_offset; }
        uint32_t os_sinit_data_version() const { return m_os_sinit_data_version; }
        uint32_t min_mle_header_version() const { return m_min_mle_header_version; }
        uint32_t capabilities() const { return m_capabilities; }
        uint8_t acm_version() const { return m_acm_version; }
        std::string acm_revision() const { return m_acm_revision; }
        uint32_t processor_id_list_offset() const { return m_processor_id_list_offset; }
        uint32_t tpm_info_list_offset() const { return m_tpm_info_list_offset; }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t::body_t* _parent() const { return m__parent; }
    };

    class processor_id_t : public kaitai::kstruct {

    public:

        processor_id_t(kaitai::kstream* p__io, kaitai_intel_acm_t::processor_id_list_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~processor_id_t();

    private:
        uint32_t m_fms;
        uint32_t m_fms_mask;
        uint64_t m_platform_id;
        uint64_t m_platform_mask;
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t::processor_id_list_t* m__parent;

    public:
        uint32_t fms() const { return m_fms; }
        uint32_t fms_mask() const { return m_fms_mask; }
        uint64_t platform_id() const { return m_platform_id; }
        uint64_t platform_mask() const { return m_platform_mask; }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t::processor_id_list_t* _parent() const { return m__parent; }
    };

    class processor_id_list_t : public kaitai::kstruct {

    public:

        processor_id_list_t(kaitai::kstream* p__io, kaitai_intel_acm_t::info_table_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~processor_id_list_t();

    private:
        uint32_t m_count;
        std::unique_ptr<std::vector<std::unique_ptr<processor_id_t>>> m_processor_ids;
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t::info_table_t* m__parent;

    public:
        uint32_t count() const { return m_count; }
        std::vector<std::unique_ptr<processor_id_t>>* processor_ids() const { return m_processor_ids.get(); }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t::info_table_t* _parent() const { return m__parent; }
    };

    class tpm_info_list_t : public kaitai::kstruct {

    public:

        tpm_info_list_t(kaitai::kstream* p__io, kaitai_intel_acm_t::info_table_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~tpm_info_list_t();

    private:
        uint32_t m_capabilities;
        uint16_t m_count;
        std::unique_ptr<std::vector<uint16_t>> m_algorithms;
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t::info_table_t* m__parent;

    public:
        uint32_t capabilities() const { return m_capabilities; }
        uint16_t count() const { return m_count; }
        std::vector<uint16_t>* algorithms() const { return m_algorithms.get(); }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t::info_table_t* _parent() const { return m__parent; }
    };

    /**
     * an XMSS-SHA2_16_256 public key without its OID, each field stored byte-reversed
     */

    class xmss_public_key_t : public kaitai::kstruct {

    public:

        xmss_public_key_t(kaitai::kstream* p__io, kaitai_intel_acm_t::header_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~xmss_public_key_t();

    private:
        std::string m_root;
        std::string m_seed;
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t::header_t* m__parent;

    public:
        std::string root() const { return m_root; }
        std::string seed() const { return m_seed; }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t::header_t* _parent() const { return m__parent; }
    };

    /**
     * an XMSS-SHA2_16_256 signature. The randomizer, the WOTS+ signature and the authentication path are each stored byte-reversed as a whole, so the 67 chains and the 16 nodes are in reverse order, the top node first
     */

    class xmss_signature_t : public kaitai::kstruct {

    public:

        xmss_signature_t(kaitai::kstream* p__io, kaitai_intel_acm_t::header_t* p__parent = nullptr, kaitai_intel_acm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~xmss_signature_t();

    private:
        uint32_t m_index;
        std::string m_randomizer;
        std::string m_wots_signature;
        std::string m_authentication_path;
        kaitai_intel_acm_t* m__root;
        kaitai_intel_acm_t::header_t* m__parent;

    public:
        uint32_t index() const { return m_index; }
        std::string randomizer() const { return m_randomizer; }
        std::string wots_signature() const { return m_wots_signature; }
        std::string authentication_path() const { return m_authentication_path; }
        kaitai_intel_acm_t* _root() const { return m__root; }
        kaitai_intel_acm_t::header_t* _parent() const { return m__parent; }
    };

private:
    bool f_body_offset;
    uint32_t m_body_offset;

public:

    /**
     * the lists of the information table are at offsets from the start of the module, not of the body
     */
    uint32_t body_offset();

private:
    std::unique_ptr<header_t> m_header;
    std::unique_ptr<body_t> m_body;
    kaitai_intel_acm_t* m__root;
    kaitai::kstruct* m__parent;
    std::string m__raw_body;
    std::unique_ptr<kaitai::kstream> m__io__raw_body;

public:
    header_t* header() const { return m_header.get(); }
    body_t* body() const { return m_body.get(); }
    kaitai_intel_acm_t* _root() const { return m__root; }
    kaitai::kstruct* _parent() const { return m__parent; }
    std::string _raw_body() const { return m__raw_body; }
    kaitai::kstream* _io__raw_body() const { return m__io__raw_body.get(); }
};
