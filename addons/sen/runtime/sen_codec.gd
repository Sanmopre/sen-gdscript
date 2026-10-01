class_name SenCodec
extends RefCounted
## Wire conversions for the Sen built-ins JSON cannot carry exactly. The jsonrpc component sends
## i64, u64 and Duration (nanoseconds) as decimal strings, since a JSON number would lose
## precision above 2^53.


const INT64_MAX := "9223372036854775807"


## i64 and Duration: decimal string to [int].
static func decode_i64(wire: Variant) -> int:
	if wire is String:
		return (wire as String).to_int()
	return int(wire)


## u64: decimal string to [int], or the [String] itself when the value is above 2^63 - 1 and does
## not fit an [int].
static func decode_u64(wire: Variant) -> Variant:
	if not wire is String:
		return int(wire)
	var text := wire as String
	# Compared as text, since String.to_int() reports an error on overflow.
	if text.length() > INT64_MAX.length() or (text.length() == INT64_MAX.length() and text > INT64_MAX):
		return text
	return text.to_int()


## i64, u64 and Duration: [int] (or a u64 [String] from [method decode_u64]) to a decimal string.
static func encode_int64(value: Variant) -> String:
	return str(value)
