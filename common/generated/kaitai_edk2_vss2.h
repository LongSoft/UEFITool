#pragma once

// This is a generated file! Please edit source .ksy file and use kaitai-struct-compiler to rebuild

class kaitai_edk2_vss2_t;

#include "../kaitai/kaitaistruct.h"
#include <stdint.h>
#include <memory>
#include <vector>

#if KAITAI_STRUCT_VERSION < 11000L
#error "Incompatible Kaitai Struct C++/STL API: version 0.11 or later is required"
#endif

class kaitai_edk2_vss2_t : public kaitai::kstruct {

public:
    class vss2_store_body_t;
    class vss2_variable_t;
    class vss2_variable_attributes_t;

    kaitai_edk2_vss2_t(kaitai::kstream* p__io, kaitai::kstruct* p__parent = nullptr, kaitai_edk2_vss2_t* p__root = nullptr);

private:
    void _read();
    void _clean_up();

public:
    ~kaitai_edk2_vss2_t();

    class vss2_store_body_t : public kaitai::kstruct {

    public:

        vss2_store_body_t(kaitai::kstream* p__io, kaitai_edk2_vss2_t* p__parent = nullptr, kaitai_edk2_vss2_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~vss2_store_body_t();

    private:
        std::unique_ptr<std::vector<std::unique_ptr<vss2_variable_t>>> m_variables;
        kaitai_edk2_vss2_t* m__root;
        kaitai_edk2_vss2_t* m__parent;

    public:
        std::vector<std::unique_ptr<vss2_variable_t>>* variables() const { return m_variables.get(); }
        kaitai_edk2_vss2_t* _root() const { return m__root; }
        kaitai_edk2_vss2_t* _parent() const { return m__parent; }
    };

    class vss2_variable_t : public kaitai::kstruct {

    public:

        vss2_variable_t(kaitai::kstream* p__io, kaitai_edk2_vss2_t::vss2_store_body_t* p__parent = nullptr, kaitai_edk2_vss2_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~vss2_variable_t();

    private:
        bool f_end_offset;
        int32_t m_end_offset;

    public:
        int32_t end_offset();

    private:
        bool f_end_offset_auth;
        int32_t m_end_offset_auth;

    public:
        int32_t end_offset_auth();

    private:
        bool f_is_auth;
        bool m_is_auth;

    public:
        bool is_auth();

    private:
        bool f_is_valid;
        bool m_is_valid;

    public:
        bool is_valid();

    private:
        bool f_len_aligned;
        int32_t m_len_aligned;

    public:
        int32_t len_aligned();

    private:
        bool f_len_aligned_auth;
        int32_t m_len_aligned_auth;

    public:
        int32_t len_aligned_auth();

    private:
        bool f_len_alignment_padding;
        int32_t m_len_alignment_padding;

    public:
        int32_t len_alignment_padding();

    private:
        bool f_len_alignment_padding_auth;
        int32_t m_len_alignment_padding_auth;

    public:
        int32_t len_alignment_padding_auth();

    private:
        bool f_len_auth_header;
        int8_t m_len_auth_header;

    public:
        int8_t len_auth_header();

    private:
        bool f_len_standard_header;
        int8_t m_len_standard_header;

    public:
        int8_t len_standard_header();

    private:
        bool f_next_signature;
        uint16_t m_next_signature;
        bool n_next_signature;

    public:
        bool _is_null_next_signature() { next_signature(); return n_next_signature; };

    private:

    public:
        uint16_t next_signature();

    private:
        bool f_next_signature_auth;
        uint16_t m_next_signature_auth;
        bool n_next_signature_auth;

    public:
        bool _is_null_next_signature_auth() { next_signature_auth(); return n_next_signature_auth; };

    private:

    public:
        uint16_t next_signature_auth();

    private:
        bool f_offset;
        int32_t m_offset;

    public:
        int32_t offset();

    private:
        std::string m_invoke_offset;
        bool n_invoke_offset;

    public:
        bool _is_null_invoke_offset() { invoke_offset(); return n_invoke_offset; };

    private:
        uint8_t m_signature_first;
        uint8_t m_signature_last;
        bool n_signature_last;

    public:
        bool _is_null_signature_last() { signature_last(); return n_signature_last; };

    private:
        uint8_t m_state;
        bool n_state;

    public:
        bool _is_null_state() { state(); return n_state; };

    private:
        uint8_t m_reserved;
        bool n_reserved;

    public:
        bool _is_null_reserved() { reserved(); return n_reserved; };

    private:
        std::unique_ptr<vss2_variable_attributes_t> m_attributes;
        bool n_attributes;

    public:
        bool _is_null_attributes() { attributes(); return n_attributes; };

    private:
        uint32_t m_len_name;
        bool n_len_name;

    public:
        bool _is_null_len_name() { len_name(); return n_len_name; };

    private:
        uint32_t m_len_data;
        bool n_len_data;

    public:
        bool _is_null_len_data() { len_data(); return n_len_data; };

    private:
        std::string m_timestamp;
        bool n_timestamp;

    public:
        bool _is_null_timestamp() { timestamp(); return n_timestamp; };

    private:
        uint32_t m_pubkey_index;
        bool n_pubkey_index;

    public:
        bool _is_null_pubkey_index() { pubkey_index(); return n_pubkey_index; };

    private:
        uint32_t m_len_name_auth;
        bool n_len_name_auth;

    public:
        bool _is_null_len_name_auth() { len_name_auth(); return n_len_name_auth; };

    private:
        uint32_t m_len_data_auth;
        bool n_len_data_auth;

    public:
        bool _is_null_len_data_auth() { len_data_auth(); return n_len_data_auth; };

    private:
        std::string m_vendor_guid;
        bool n_vendor_guid;

    public:
        bool _is_null_vendor_guid() { vendor_guid(); return n_vendor_guid; };

    private:
        std::string m_name_auth;
        bool n_name_auth;

    public:
        bool _is_null_name_auth() { name_auth(); return n_name_auth; };

    private:
        std::string m_data_auth;
        bool n_data_auth;

    public:
        bool _is_null_data_auth() { data_auth(); return n_data_auth; };

    private:
        std::string m_invoke_end_offset_auth;
        bool n_invoke_end_offset_auth;

    public:
        bool _is_null_invoke_end_offset_auth() { invoke_end_offset_auth(); return n_invoke_end_offset_auth; };

    private:
        std::string m_alignment_padding_auth;
        bool n_alignment_padding_auth;

    public:
        bool _is_null_alignment_padding_auth() { alignment_padding_auth(); return n_alignment_padding_auth; };

    private:
        std::string m_name;
        bool n_name;

    public:
        bool _is_null_name() { name(); return n_name; };

    private:
        std::string m_data;
        bool n_data;

    public:
        bool _is_null_data() { data(); return n_data; };

    private:
        std::string m_invoke_end_offset;
        bool n_invoke_end_offset;

    public:
        bool _is_null_invoke_end_offset() { invoke_end_offset(); return n_invoke_end_offset; };

    private:
        std::string m_alignment_padding;
        bool n_alignment_padding;

    public:
        bool _is_null_alignment_padding() { alignment_padding(); return n_alignment_padding; };

    private:
        kaitai_edk2_vss2_t* m__root;
        kaitai_edk2_vss2_t::vss2_store_body_t* m__parent;

    public:
        std::string invoke_offset() const { return m_invoke_offset; }
        uint8_t signature_first() const { return m_signature_first; }
        uint8_t signature_last() const { return m_signature_last; }
        uint8_t state() const { return m_state; }
        uint8_t reserved() const { return m_reserved; }
        vss2_variable_attributes_t* attributes() const { return m_attributes.get(); }
        uint32_t len_name() const { return m_len_name; }
        uint32_t len_data() const { return m_len_data; }
        std::string timestamp() const { return m_timestamp; }
        uint32_t pubkey_index() const { return m_pubkey_index; }
        uint32_t len_name_auth() const { return m_len_name_auth; }
        uint32_t len_data_auth() const { return m_len_data_auth; }
        std::string vendor_guid() const { return m_vendor_guid; }
        std::string name_auth() const { return m_name_auth; }
        std::string data_auth() const { return m_data_auth; }
        std::string invoke_end_offset_auth() const { return m_invoke_end_offset_auth; }
        std::string alignment_padding_auth() const { return m_alignment_padding_auth; }
        std::string name() const { return m_name; }
        std::string data() const { return m_data; }
        std::string invoke_end_offset() const { return m_invoke_end_offset; }
        std::string alignment_padding() const { return m_alignment_padding; }
        kaitai_edk2_vss2_t* _root() const { return m__root; }
        kaitai_edk2_vss2_t::vss2_store_body_t* _parent() const { return m__parent; }
    };

    class vss2_variable_attributes_t : public kaitai::kstruct {

    public:

        vss2_variable_attributes_t(kaitai::kstream* p__io, kaitai_edk2_vss2_t::vss2_variable_t* p__parent = nullptr, kaitai_edk2_vss2_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~vss2_variable_attributes_t();

    private:
        bool m_non_volatile;
        bool m_boot_service;
        bool m_runtime;
        bool m_hw_error_record;
        bool m_auth_write;
        bool m_time_based_auth;
        bool m_append_write;
        uint64_t m_reserved;
        kaitai_edk2_vss2_t* m__root;
        kaitai_edk2_vss2_t::vss2_variable_t* m__parent;

    public:
        bool non_volatile() const { return m_non_volatile; }
        bool boot_service() const { return m_boot_service; }
        bool runtime() const { return m_runtime; }
        bool hw_error_record() const { return m_hw_error_record; }
        bool auth_write() const { return m_auth_write; }
        bool time_based_auth() const { return m_time_based_auth; }
        bool append_write() const { return m_append_write; }
        uint64_t reserved() const { return m_reserved; }
        kaitai_edk2_vss2_t* _root() const { return m__root; }
        kaitai_edk2_vss2_t::vss2_variable_t* _parent() const { return m__parent; }
    };

private:
    bool f_len_vss2_store_header;
    int32_t m_len_vss2_store_header;

public:
    int32_t len_vss2_store_header();

private:
    std::string m_signature;
    uint32_t m_vss2_size;
    uint8_t m_format;
    uint8_t m_state;
    uint16_t m_reserved;
    uint32_t m_reserved1;
    std::unique_ptr<vss2_store_body_t> m_body;
    kaitai_edk2_vss2_t* m__root;
    kaitai::kstruct* m__parent;
    std::string m__raw_body;
    std::unique_ptr<kaitai::kstream> m__io__raw_body;

public:
    std::string signature() const { return m_signature; }
    uint32_t vss2_size() const { return m_vss2_size; }
    uint8_t format() const { return m_format; }
    uint8_t state() const { return m_state; }
    uint16_t reserved() const { return m_reserved; }
    uint32_t reserved1() const { return m_reserved1; }
    vss2_store_body_t* body() const { return m_body.get(); }
    kaitai_edk2_vss2_t* _root() const { return m__root; }
    kaitai::kstruct* _parent() const { return m__parent; }
    std::string _raw_body() const { return m__raw_body; }
    kaitai::kstream* _io__raw_body() const { return m__io__raw_body.get(); }
};
