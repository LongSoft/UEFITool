#pragma once

// This is a generated file! Please edit source .ksy file and use kaitai-struct-compiler to rebuild

class kaitai_insyde_fdm_t;

#include "../kaitai/kaitaistruct.h"
#include <stdint.h>
#include <memory>
#include <vector>

#if KAITAI_STRUCT_VERSION < 11000L
#error "Incompatible Kaitai Struct C++/STL API: version 0.11 or later is required"
#endif

class kaitai_insyde_fdm_t : public kaitai::kstruct {

public:
    class fdm_entries_t;
    class fdm_entry_t;

    kaitai_insyde_fdm_t(kaitai::kstream* p__io, kaitai::kstruct* p__parent = nullptr, kaitai_insyde_fdm_t* p__root = nullptr);

private:
    void _read();
    void _clean_up();

public:
    ~kaitai_insyde_fdm_t();

    class fdm_entries_t : public kaitai::kstruct {

    public:

        fdm_entries_t(kaitai::kstream* p__io, kaitai_insyde_fdm_t* p__parent = nullptr, kaitai_insyde_fdm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~fdm_entries_t();

    private:
        std::unique_ptr<std::vector<std::unique_ptr<fdm_entry_t>>> m_entries;
        kaitai_insyde_fdm_t* m__root;
        kaitai_insyde_fdm_t* m__parent;

    public:
        std::vector<std::unique_ptr<fdm_entry_t>>* entries() const { return m_entries.get(); }
        kaitai_insyde_fdm_t* _root() const { return m__root; }
        kaitai_insyde_fdm_t* _parent() const { return m__parent; }
    };

    class fdm_entry_t : public kaitai::kstruct {

    public:

        fdm_entry_t(kaitai::kstream* p__io, kaitai_insyde_fdm_t::fdm_entries_t* p__parent = nullptr, kaitai_insyde_fdm_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~fdm_entry_t();

    private:
        bool f_region_base;
        int32_t m_region_base;

    public:
        int32_t region_base();

    private:
        std::string m_guid;
        std::string m_region_id;
        uint64_t m_region_offset;
        uint64_t m_region_size;
        uint32_t m_attributes;
        std::string m_hash;
        kaitai_insyde_fdm_t* m__root;
        kaitai_insyde_fdm_t::fdm_entries_t* m__parent;

    public:
        std::string guid() const { return m_guid; }
        std::string region_id() const { return m_region_id; }
        uint64_t region_offset() const { return m_region_offset; }
        uint64_t region_size() const { return m_region_size; }
        uint32_t attributes() const { return m_attributes; }
        std::string hash() const { return m_hash; }
        kaitai_insyde_fdm_t* _root() const { return m__root; }
        kaitai_insyde_fdm_t::fdm_entries_t* _parent() const { return m__parent; }
    };

private:
    bool f_entries;
    std::unique_ptr<fdm_entries_t> m_entries;
    bool n_entries;

public:
    bool _is_null_entries() { entries(); return n_entries; };

private:

public:
    fdm_entries_t* entries();

private:
    bool f_valid_entry_format;
    int8_t m_valid_entry_format;

public:
    int8_t valid_entry_format();

private:
    bool f_valid_entry_size;
    uint32_t m_valid_entry_size;

public:
    uint32_t valid_entry_size();

private:
    uint32_t m_signature;
    uint32_t m_store_size;
    uint32_t m_data_offset;
    uint32_t m_entry_size;
    uint8_t m_entry_format;
    uint8_t m_revision;
    uint8_t m_num_extensions;
    uint8_t m_checksum;
    uint64_t m_fd_base_address;
    kaitai_insyde_fdm_t* m__root;
    kaitai::kstruct* m__parent;
    std::string m__raw_entries;
    bool n__raw_entries;

public:
    bool _is_null__raw_entries() { _raw_entries(); return n__raw_entries; };

private:
    std::unique_ptr<kaitai::kstream> m__io__raw_entries;

public:
    uint32_t signature() const { return m_signature; }
    uint32_t store_size() const { return m_store_size; }
    uint32_t data_offset() const { return m_data_offset; }
    uint32_t entry_size() const { return m_entry_size; }
    uint8_t entry_format() const { return m_entry_format; }
    uint8_t revision() const { return m_revision; }
    uint8_t num_extensions() const { return m_num_extensions; }
    uint8_t checksum() const { return m_checksum; }
    uint64_t fd_base_address() const { return m_fd_base_address; }
    kaitai_insyde_fdm_t* _root() const { return m__root; }
    kaitai::kstruct* _parent() const { return m__parent; }
    std::string _raw_entries() const { return m__raw_entries; }
    kaitai::kstream* _io__raw_entries() const { return m__io__raw_entries.get(); }
};
