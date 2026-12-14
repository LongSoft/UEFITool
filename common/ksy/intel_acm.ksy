meta:
  id: intel_acm
  title: Intel Authenticated Code Module
  application: Intel x86 firmware
  file-extension: acm
  tags:
    - executable
    - firmware
  license: CC0-1.0
  ks-version: 0.9
  endian: le

enums:
  module_subtype:
    0: txt
    1: startup
    3: boot_guard

  known_header_version:
    0x00000000: v0_0
    0x00030000: v3_0
    0x00040000: v4_0
    0x00050004: v5_4

seq:
- id: header
  type: header
- id: body
  size: 4 * (header.module_size - header.header_size - header.scratch_space_size)
  type: body

instances:
  body_offset:
    value: (4 * (header.header_size + header.scratch_space_size)).as<u4>
    doc: the lists of the information table are at offsets from the start of the module, not of the body

types:
  header:
    seq:
    - id: module_type
      type: u2
      valid: 0x0002
    - id: module_subtype
      type: u2
      enum: module_subtype
    - id: header_size
      type: u4
      doc: counted in 4 byte increments
    - id: header_version
      type: u4
    - id: chipset_id
      type: u2
    - id: flags
      type: u2
    - id: module_vendor
      type: u4
      valid: 0x8086
    - id: date_day
      type: u1
      doc: BCD
    - id: date_month
      type: u1
      doc: BCD
    - id: date_year
      type: u2
      doc: BCD
    - id: module_size
      type: u4
      doc: counted in 4 byte increments
    - id: acm_svn
      type: u2
    - id: se_svn
      type: u2
    - id: code_control_flags
      type: u4
    - id: error_entry_point
      type: u4
    - id: gdt_max
      type: u4
    - id: gdt_base
      type: u4
    - id: segment_sel
      type: u4
    - id: entry_point
      type: u4
    - id: reserved
      size: 64
    - id: key_size
      type: u4
      doc: counted in 4 byte increments
    - id: scratch_space_size
      type: u4
      doc: counted in 4 byte increments
    - id: rsa_public_key
      size: (4 * key_size)
    - id: rsa_exponent
      type: u4
      if: header_version == 0
    - id: rsa_signature
      size: (4 * key_size)
    - id: xmss_public_key
      type: xmss_public_key
      if: has_xmss
    - id: xmss_signature
      type: xmss_signature
      if: has_xmss
    - id: extension
      size: '4 * header_size > fields_size ? 4 * header_size - fields_size : 0'
      doc: header versions 4.0 and 5.4 end with 60 reserved bytes, header_size covers them
    - id: scratch_space
      size: (4 * scratch_space_size)
    instances:
      has_xmss:
        value: '(header_version == 0x40000 or header_version == 0x50004)
          and 4 * header_size >= 128 + 8 * key_size + 2756'
        doc: header versions 4.0 and 5.4 add an XMSS public key and signature after the RSA signature
      fields_size:
        value: '(128 + 8 * key_size + (header_version == 0 ? 4 : 0) + (has_xmss ? 2756 : 0)).as<u4>'
        doc: the fixed fields, the RSA key and signature, the exponent of version 0 and the XMSS fields

  xmss_public_key:
    doc: an XMSS-SHA2_16_256 public key without its OID, each field stored byte-reversed
    seq:
    - id: root
      size: 32
    - id: seed
      size: 32

  xmss_signature:
    doc: >
      an XMSS-SHA2_16_256 signature. The randomizer, the WOTS+ signature and the authentication path are each
      stored byte-reversed as a whole, so the 67 chains and the 16 nodes are in reverse order, the top node first
    seq:
    - id: index
      type: u4
    - id: randomizer
      size: 32
    - id: wots_signature
      size: 67 * 32
    - id: authentication_path
      size: 16 * 32

  body:
    seq:
    - id: info
      type: info_table
      if: _io.size >= 48
    instances:
      has_info:
        value: '_io.size >= 48 and info.uuid == [0xaa, 0x3a, 0xc0, 0x7f, 0xa7, 0x46, 0xdb, 0x18,
          0x2e, 0xac, 0x69, 0x8f, 0x8d, 0x41, 0x7f, 0x5a]'
        doc: the information table is the start of the body, older Boot Guard ACMs have none

  info_table:
    seq:
    - id: uuid
      size: 16
    - id: chipset_acm_type
      type: u1
    - id: version
      type: u1
    - id: length
      type: u2
    - id: chipset_id_list_offset
      type: u4
    - id: os_sinit_data_version
      type: u4
    - id: min_mle_header_version
      type: u4
    - id: capabilities
      type: u4
    - id: acm_version
      type: u1
    - id: acm_revision
      size: 3
    - id: processor_id_list_offset
      type: u4
      if: version >= 4
    - id: tpm_info_list_offset
      type: u4
      if: version >= 5
    instances:
      chipset_id_list:
        pos: chipset_id_list_offset - _root.body_offset
        type: chipset_id_list
        if: 'chipset_id_list_offset >= _root.body_offset
          and chipset_id_list_offset - _root.body_offset <= _io.size - 4'
      processor_id_list:
        pos: processor_id_list_offset - _root.body_offset
        type: processor_id_list
        if: 'version >= 4 and processor_id_list_offset >= _root.body_offset
          and processor_id_list_offset - _root.body_offset <= _io.size - 4'
      tpm_info_list:
        pos: tpm_info_list_offset - _root.body_offset
        type: tpm_info_list
        if: 'version >= 5 and tpm_info_list_offset >= _root.body_offset
          and tpm_info_list_offset - _root.body_offset <= _io.size - 6'

  chipset_id_list:
    seq:
    - id: count
      type: u4
    - id: chipset_ids
      type: chipset_id
      repeat: expr
      repeat-expr: count

  chipset_id:
    seq:
    - id: flags
      type: u4
    - id: vendor_id
      type: u2
    - id: device_id
      type: u2
    - id: revision_id
      type: u2
    - id: reserved
      size: 6

  processor_id_list:
    seq:
    - id: count
      type: u4
    - id: processor_ids
      type: processor_id
      repeat: expr
      repeat-expr: count

  processor_id:
    seq:
    - id: fms
      type: u4
    - id: fms_mask
      type: u4
    - id: platform_id
      type: u8
    - id: platform_mask
      type: u8

  tpm_info_list:
    seq:
    - id: capabilities
      type: u4
    - id: count
      type: u2
    - id: algorithms
      type: u2
      repeat: expr
      repeat-expr: count
