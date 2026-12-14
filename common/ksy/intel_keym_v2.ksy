meta:
  id: intel_keym_v2
  title: Intel BootGuard Key Manifest v2
  application: Intel x86 firmware
  file-extension: keym_v2
  tags:
    - firmware
  license: CC0-1.0
  ks-version: 0.9
  endian: le

enums:
  structure_ids:
    0x5f5f4d59454b5f5f: keym

  km_usage_flags:
    1: boot_policy_manifest
    2: fit_patch_manifest
    4: acm_manifest
    8: sdev
    16: pfr_root_key

seq:
- id: header
  type: header
- id: key_signature_offset
  type: u2
- id: reserved
  type: u1
  repeat: expr
  repeat-expr: 3
- id: km_version
  type: u1
- id: km_svn
  type: u1
- id: km_id
  type: u1
- id: fpf_hash_algorithm_id
  type: u2
- id: num_km_hashes
  type: u2
- id: km_hashes
  type: km_hash
  repeat: expr
  repeat-expr: num_km_hashes
- id: key_signature
  type: key_signature

types:
  header:
    seq:
    - id: structure_id
      type: u8
      enum: structure_ids
      valid: structure_ids::keym
    - id: version
      type: u1
      valid:
        expr: _ >= 0x20
    - id: header_specific
      type: u1
    - id: total_size
      type: u2
      valid: 0x0

  km_hash:
    seq:
    - id: usage_flags
      type: u8
    - id: hash_algorithm_id
      type: u2
    - id: len_hash
      type: u2
    - id: hash
      size: len_hash

  public_key:
    doc: An RSA key is its exponent and modulus, an ECC key its coordinates Qx and Qy, each of size_bits
    seq:
    - id: version
      type: u1
    - id: size_bits
      type: u2
    - id: exponent
      type: u4
      if: not _parent.is_ecc
    - id: modulus
      size: size_bits / 8
      if: not _parent.is_ecc
    - id: qx
      size: size_bits / 8
      if: _parent.is_ecc
    - id: qy
      size: size_bits / 8
      if: _parent.is_ecc

  signature:
    doc: An ECC signature is R and S, each as long as a coordinate of the key
    seq:
    - id: version
      type: u1
    - id: size_bits
      type: u2
    - id: hash_algorithm_id
      type: u2
    - id: signature
      size: size_bits / 8
      if: not _parent.is_ecc
    - id: r
      size: size_bits / 8
      if: _parent.is_ecc
    - id: s
      size: size_bits / 8
      if: _parent.is_ecc

  key_signature:
    seq:
    - id: version
      type: u1
    - id: key_id
      type: u2
      doc: The key algorithm, 0001h for RSA and 0023h for ECC, which ECDSA and SM2 signatures use
    - id: public_key
      type: public_key
    - id: sig_scheme
      type: u2
    - id: signature
      type: signature
    instances:
      is_ecc:
        value: key_id == 0x23
