#pragma once

#include <cstdint>

namespace prf::control::protocol::wire {

/// Canonical integer keys for decoded control request envelope.
///
/// The request map supports exactly one required path and optional args map.
enum class RequestKey : uint8_t {
    Path = 0,
    Args = 1,
};

/// Canonical integer keys used in control response envelope and payload sections.
///
/// `0..9` are shared envelope keys.
/// `10..49` are kind-specific payload key ranges.
enum class ResponseKey : uint8_t {
    Status = 0,
    Kind = 1,
    Path = 2,
    ErrorCode = 3,
    ErrorDetail = 4,
    Descriptors = 10,
    Groups = 11,
    Targets = 20,
    Fields = 21,
    Values = 30,
    Items = 40,
};

/// Operation result in response envelope (`0=status`).
enum class Status : uint8_t {
    Ok = 0,
    Error = 1,
};

/// Response payload family in response envelope (`1=kind`).
enum class Kind : uint8_t {
    SchemaCatalog = 0,
    SchemaTarget = 1,
    Data = 2,
    List = 3,
};

/// Command authorization policy published in schema catalogs.
enum class AuthPolicy : uint8_t {
    PublicRead = 0,
    Signed = 1,
    AdminOnly = 2,
};

/// Command path matching mode published in schema catalogs.
enum class MatchMode : uint8_t {
    Exact = 0,
    Prefix = 1,
};

/// Field access mode used by schema-target field metadata.
enum class AccessMode : uint8_t {
    ReadOnly = 0,
    WriteOnly = 1,
    ReadWrite = 2,
};

/// Scalar field type metadata used by schema-target field metadata.
enum class WireType : uint8_t {
    Bool = 0,
    Int64 = 1,
    UInt64 = 2,
    Double = 3,
    String = 4,
    Bytes = 5,
    Ip4 = 6,
};

}  // namespace prf::control::protocol::wire
