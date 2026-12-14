#pragma once

// This is a generated file! Please edit source .ksy file and use kaitai-struct-compiler to rebuild

class kaitai_intel_keym_v2_t;

#include "../kaitai/kaitaistruct.h"
#include <stdint.h>
#include <memory>
#include <set>
#include <vector>

#if KAITAI_STRUCT_VERSION < 11000L
#error "Incompatible Kaitai Struct C++/STL API: version 0.11 or later is required"
#endif

class kaitai_intel_keym_v2_t : public kaitai::kstruct {

public:
    class header_t;
    class key_signature_t;
    class km_hash_t;
    class public_key_t;
    class signature_t;

    enum km_usage_flags_t {
        KM_USAGE_FLAGS_BOOT_POLICY_MANIFEST = 1,
        KM_USAGE_FLAGS_FIT_PATCH_MANIFEST = 2,
        KM_USAGE_FLAGS_ACM_MANIFEST = 4,
        KM_USAGE_FLAGS_SDEV = 8,
        KM_USAGE_FLAGS_PFR_ROOT_KEY = 16
    };
    static bool _is_defined_km_usage_flags_t(km_usage_flags_t v);

private:
    static const std::set<km_usage_flags_t> _values_km_usage_flags_t;

public:

    enum structure_ids_t : uint64_t {
        STRUCTURE_IDS_KEYM = 6872296602200661855LL
    };
    static bool _is_defined_structure_ids_t(structure_ids_t v);

private:
    static const std::set<structure_ids_t> _values_structure_ids_t;

public:

    kaitai_intel_keym_v2_t(kaitai::kstream* p__io, kaitai::kstruct* p__parent = nullptr, kaitai_intel_keym_v2_t* p__root = nullptr);

private:
    void _read();
    void _clean_up();

public:
    ~kaitai_intel_keym_v2_t();

    class header_t : public kaitai::kstruct {

    public:

        header_t(kaitai::kstream* p__io, kaitai_intel_keym_v2_t* p__parent = nullptr, kaitai_intel_keym_v2_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~header_t();

    private:
        structure_ids_t m_structure_id;
        uint8_t m_version;
        uint8_t m_header_specific;
        uint16_t m_total_size;
        kaitai_intel_keym_v2_t* m__root;
        kaitai_intel_keym_v2_t* m__parent;

    public:
        structure_ids_t structure_id() const { return m_structure_id; }
        uint8_t version() const { return m_version; }
        uint8_t header_specific() const { return m_header_specific; }
        uint16_t total_size() const { return m_total_size; }
        kaitai_intel_keym_v2_t* _root() const { return m__root; }
        kaitai_intel_keym_v2_t* _parent() const { return m__parent; }
    };

    class key_signature_t : public kaitai::kstruct {

    public:

        key_signature_t(kaitai::kstream* p__io, kaitai_intel_keym_v2_t* p__parent = nullptr, kaitai_intel_keym_v2_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~key_signature_t();

    private:
        bool f_is_ecc;
        bool m_is_ecc;

    public:
        bool is_ecc();

    private:
        uint8_t m_version;
        uint16_t m_key_id;
        std::unique_ptr<public_key_t> m_public_key;
        uint16_t m_sig_scheme;
        std::unique_ptr<signature_t> m_signature;
        kaitai_intel_keym_v2_t* m__root;
        kaitai_intel_keym_v2_t* m__parent;

    public:
        uint8_t version() const { return m_version; }

        /**
         * The key algorithm, 0001h for RSA and 0023h for ECC, which ECDSA and SM2 signatures use
         */
        uint16_t key_id() const { return m_key_id; }
        public_key_t* public_key() const { return m_public_key.get(); }
        uint16_t sig_scheme() const { return m_sig_scheme; }
        signature_t* signature() const { return m_signature.get(); }
        kaitai_intel_keym_v2_t* _root() const { return m__root; }
        kaitai_intel_keym_v2_t* _parent() const { return m__parent; }
    };

    class km_hash_t : public kaitai::kstruct {

    public:

        km_hash_t(kaitai::kstream* p__io, kaitai_intel_keym_v2_t* p__parent = nullptr, kaitai_intel_keym_v2_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~km_hash_t();

    private:
        uint64_t m_usage_flags;
        uint16_t m_hash_algorithm_id;
        uint16_t m_len_hash;
        std::string m_hash;
        kaitai_intel_keym_v2_t* m__root;
        kaitai_intel_keym_v2_t* m__parent;

    public:
        uint64_t usage_flags() const { return m_usage_flags; }
        uint16_t hash_algorithm_id() const { return m_hash_algorithm_id; }
        uint16_t len_hash() const { return m_len_hash; }
        std::string hash() const { return m_hash; }
        kaitai_intel_keym_v2_t* _root() const { return m__root; }
        kaitai_intel_keym_v2_t* _parent() const { return m__parent; }
    };

    /**
     * An RSA key is its exponent and modulus, an ECC key its coordinates Qx and Qy, each of size_bits
     */

    class public_key_t : public kaitai::kstruct {

    public:

        public_key_t(kaitai::kstream* p__io, kaitai_intel_keym_v2_t::key_signature_t* p__parent = nullptr, kaitai_intel_keym_v2_t* p__root = nullptr);

    private:
        void _read();
        void _clean_up();

    public:
        ~public_key_t();

    private:
        uint8_t m_version;
        uint16_t m_size_bits;
        uint32_t m_exponent;
        bool n_exponent;

    public:
        bool _is_null_exponent() { exponent(); return n_exponent; };

    private:
        std::string m_modulus;
        bool n_modulus;

    public:
        bool _is_null_modulus() { modulus(); return n_modulus; };

    private:
        std::string m_qx;
        bool n_qx;

    public:
        bool _is_null_qx() { qx(); return n_qx; };

    private:
        std::string m_qy;
        bool n_qy;

    public:
        bool _is_null_qy() { qy(); return n_qy; };

    private:
        kaitai_intel_keym_v2_t* m__root;
        kaitai_intel_keym_v2_t::key_signature_t* m__parent;

    public:
        uint8_t version() const { return m_version; }
        uint16_t size_bits() const { return m_size_bits; }
        uint32_t exponent() const { return m_exponent; }
        std::string modulus() const { return m_modulus; }
        std::string qx() const { return m_qx; }
        std::string qy() const { return m_qy; }
        kaitai_intel_keym_v2_t* _root() const { return m__root; }
        kaitai_intel_keym_v2_t::key_signature_t* _parent() const { return m__parent; }
    };

    /**
     * An ECC signature is R and S, each as long as a coordinate of the key
     */

    class signature_t : public kaitai::kstruct {

    public:

        signature_t(kaitai::kstream* p__io, kaitai_intel_keym_v2_t::key_signature_t* p__parent = nullptr, kaitai_intel_keym_v2_t* p__root = nullptr);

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
        bool n_signature;

    public:
        bool _is_null_signature() { signature(); return n_signature; };

    private:
        std::string m_r;
        bool n_r;

    public:
        bool _is_null_r() { r(); return n_r; };

    private:
        std::string m_s;
        bool n_s;

    public:
        bool _is_null_s() { s(); return n_s; };

    private:
        kaitai_intel_keym_v2_t* m__root;
        kaitai_intel_keym_v2_t::key_signature_t* m__parent;

    public:
        uint8_t version() const { return m_version; }
        uint16_t size_bits() const { return m_size_bits; }
        uint16_t hash_algorithm_id() const { return m_hash_algorithm_id; }
        std::string signature() const { return m_signature; }
        std::string r() const { return m_r; }
        std::string s() const { return m_s; }
        kaitai_intel_keym_v2_t* _root() const { return m__root; }
        kaitai_intel_keym_v2_t::key_signature_t* _parent() const { return m__parent; }
    };

private:
    std::unique_ptr<header_t> m_header;
    uint16_t m_key_signature_offset;
    std::unique_ptr<std::vector<uint8_t>> m_reserved;
    uint8_t m_km_version;
    uint8_t m_km_svn;
    uint8_t m_km_id;
    uint16_t m_fpf_hash_algorithm_id;
    uint16_t m_num_km_hashes;
    std::unique_ptr<std::vector<std::unique_ptr<km_hash_t>>> m_km_hashes;
    std::unique_ptr<key_signature_t> m_key_signature;
    kaitai_intel_keym_v2_t* m__root;
    kaitai::kstruct* m__parent;

public:
    header_t* header() const { return m_header.get(); }
    uint16_t key_signature_offset() const { return m_key_signature_offset; }
    std::vector<uint8_t>* reserved() const { return m_reserved.get(); }
    uint8_t km_version() const { return m_km_version; }
    uint8_t km_svn() const { return m_km_svn; }
    uint8_t km_id() const { return m_km_id; }
    uint16_t fpf_hash_algorithm_id() const { return m_fpf_hash_algorithm_id; }
    uint16_t num_km_hashes() const { return m_num_km_hashes; }
    std::vector<std::unique_ptr<km_hash_t>>* km_hashes() const { return m_km_hashes.get(); }
    key_signature_t* key_signature() const { return m_key_signature.get(); }
    kaitai_intel_keym_v2_t* _root() const { return m__root; }
    kaitai::kstruct* _parent() const { return m__parent; }
};
