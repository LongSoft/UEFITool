#pragma once

// This is a generated file! Please edit source .ksy file and use kaitai-struct-compiler to rebuild

class kaitai_intel_keym_v1_t;

#include "../kaitai/kaitaistruct.h"
#include <stdint.h>
#include <memory>
#include <set>

#if KAITAI_STRUCT_VERSION < 11000L
#error "Incompatible Kaitai Struct C++/STL API: version 0.11 or later is required"
#endif

class kaitai_intel_keym_v1_t : public kaitai::kstruct {

public:
    class key_signature_t;
    class km_hash_t;
    class public_key_t;
    class signature_t;

    enum structure_ids_t : uint64_t {
        STRUCTURE_IDS_KEYM = 6872296602200661855LL
    };
    static bool _is_defined_structure_ids_t(structure_ids_t v);

private:
    static const std::set<structure_ids_t> _values_structure_ids_t;

public:

    kaitai_intel_keym_v1_t(kaitai::kstream* p__io, kaitai::kstruct* p__parent = nullptr, kaitai_intel_keym_v1_t* p__root = nullptr);

private:
    void _read();
    void _clean_up();

public:
    ~kaitai_intel_keym_v1_t();

    class key_signature_t : public kaitai::kstruct {

    public:

        key_signature_t(kaitai::kstream* p__io, kaitai_intel_keym_v1_t* p__parent = nullptr, kaitai_intel_keym_v1_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~key_signature_t();

    private:
        uint8_t m_version;
        uint16_t m_key_id;
        std::unique_ptr<public_key_t> m_public_key;
        uint16_t m_sig_scheme;
        std::unique_ptr<signature_t> m_signature;
        kaitai_intel_keym_v1_t* m__root;
        kaitai_intel_keym_v1_t* m__parent;

    public:
        uint8_t version() const { return m_version; }
        uint16_t key_id() const { return m_key_id; }
        public_key_t* public_key() const { return m_public_key.get(); }
        uint16_t sig_scheme() const { return m_sig_scheme; }
        signature_t* signature() const { return m_signature.get(); }
        kaitai_intel_keym_v1_t* _root() const { return m__root; }
        kaitai_intel_keym_v1_t* _parent() const { return m__parent; }
    };

    class km_hash_t : public kaitai::kstruct {

    public:

        km_hash_t(kaitai::kstream* p__io, kaitai_intel_keym_v1_t* p__parent = nullptr, kaitai_intel_keym_v1_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~km_hash_t();

    private:
        uint16_t m_hash_algorithm_id;
        uint16_t m_len_hash;
        std::string m_hash;
        kaitai_intel_keym_v1_t* m__root;
        kaitai_intel_keym_v1_t* m__parent;

    public:
        uint16_t hash_algorithm_id() const { return m_hash_algorithm_id; }
        uint16_t len_hash() const { return m_len_hash; }
        std::string hash() const { return m_hash; }
        kaitai_intel_keym_v1_t* _root() const { return m__root; }
        kaitai_intel_keym_v1_t* _parent() const { return m__parent; }
    };

    class public_key_t : public kaitai::kstruct {

    public:

        public_key_t(kaitai::kstream* p__io, kaitai_intel_keym_v1_t::key_signature_t* p__parent = nullptr, kaitai_intel_keym_v1_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~public_key_t();

    private:
        uint8_t m_version;
        uint16_t m_size_bits;
        uint32_t m_exponent;
        std::string m_modulus;
        kaitai_intel_keym_v1_t* m__root;
        kaitai_intel_keym_v1_t::key_signature_t* m__parent;

    public:
        uint8_t version() const { return m_version; }
        uint16_t size_bits() const { return m_size_bits; }
        uint32_t exponent() const { return m_exponent; }
        std::string modulus() const { return m_modulus; }
        kaitai_intel_keym_v1_t* _root() const { return m__root; }
        kaitai_intel_keym_v1_t::key_signature_t* _parent() const { return m__parent; }
    };

    class signature_t : public kaitai::kstruct {

    public:

        signature_t(kaitai::kstream* p__io, kaitai_intel_keym_v1_t::key_signature_t* p__parent = nullptr, kaitai_intel_keym_v1_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~signature_t();

    private:
        uint8_t m_version;
        uint16_t m_size_bits;
        uint16_t m_hash_algorithm_id;
        std::string m_signature;
        kaitai_intel_keym_v1_t* m__root;
        kaitai_intel_keym_v1_t::key_signature_t* m__parent;

    public:
        uint8_t version() const { return m_version; }
        uint16_t size_bits() const { return m_size_bits; }
        uint16_t hash_algorithm_id() const { return m_hash_algorithm_id; }
        std::string signature() const { return m_signature; }
        kaitai_intel_keym_v1_t* _root() const { return m__root; }
        kaitai_intel_keym_v1_t::key_signature_t* _parent() const { return m__parent; }
    };

private:
    structure_ids_t m_structure_id;
    uint8_t m_version;
    uint8_t m_km_version;
    uint8_t m_km_svn;
    uint8_t m_km_id;
    std::unique_ptr<km_hash_t> m_km_hash;
    std::unique_ptr<key_signature_t> m_key_signature;
    kaitai_intel_keym_v1_t* m__root;
    kaitai::kstruct* m__parent;

public:
    structure_ids_t structure_id() const { return m_structure_id; }
    uint8_t version() const { return m_version; }
    uint8_t km_version() const { return m_km_version; }
    uint8_t km_svn() const { return m_km_svn; }
    uint8_t km_id() const { return m_km_id; }
    km_hash_t* km_hash() const { return m_km_hash.get(); }
    key_signature_t* key_signature() const { return m_key_signature.get(); }
    kaitai_intel_keym_v1_t* _root() const { return m__root; }
    kaitai::kstruct* _parent() const { return m__parent; }
};
