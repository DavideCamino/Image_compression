#![forbid(unsafe_code)]

/// Default size target in decimal bytes. The compression core itself is Phase 2.
pub const DEFAULT_TARGET_BYTES: u64 = 1_000_000;

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn default_target_is_one_decimal_megabyte() {
        assert_eq!(DEFAULT_TARGET_BYTES, 1_000_000);
    }
}
