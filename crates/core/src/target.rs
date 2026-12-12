use std::num::NonZeroU64;

use thiserror::Error;

pub const DEFAULT_TARGET_BYTES: u64 = 1_000_000;

/// The target length of each complete JPEG, measured in bytes.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SizeTarget(NonZeroU64);

/// Decimal units as displayed in the size picker.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SizeUnit {
    Kilobytes,
    Megabytes,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Error)]
pub enum SizeTargetError {
    #[error("enter a positive decimal size")]
    InvalidNumber,
    #[error("the size must be at least one byte")]
    Zero,
    #[error("the size must be a whole number of bytes")]
    FractionalByte,
    #[error("the size is too large")]
    Overflow,
}

impl SizeTarget {
    pub fn from_bytes(bytes: u64) -> Result<Self, SizeTargetError> {
        NonZeroU64::new(bytes)
            .map(Self)
            .ok_or(SizeTargetError::Zero)
    }

    pub fn bytes(self) -> u64 {
        self.0.get()
    }

    /// Parse a decimal number (no grouping or exponent) without rounding or floats.
    /// A UI accepting other decimal separators should normalize them before calling this.
    pub fn parse(value: &str, unit: SizeUnit) -> Result<Self, SizeTargetError> {
        let value = value.trim();
        let (whole, fraction) = match value.split_once('.') {
            Some((whole, fraction)) if is_digits(fraction) => (whole, fraction),
            Some(_) => return Err(SizeTargetError::InvalidNumber),
            None => (value, ""),
        };
        if !is_digits(whole) {
            return Err(SizeTargetError::InvalidNumber);
        }
        let places = match unit {
            SizeUnit::Kilobytes => 3,
            SizeUnit::Megabytes => 6,
        };
        let fraction = fraction.trim_end_matches('0');
        if fraction.len() > places as usize {
            return Err(SizeTargetError::FractionalByte);
        }
        let whole = whole
            .parse::<u64>()
            .map_err(|_| SizeTargetError::Overflow)?;
        let fraction_bytes =
            fraction.parse::<u64>().unwrap_or(0) * 10u64.pow(places - fraction.len() as u32);
        let bytes = whole
            .checked_mul(10u64.pow(places))
            .and_then(|bytes| bytes.checked_add(fraction_bytes))
            .ok_or(SizeTargetError::Overflow)?;
        Self::from_bytes(bytes)
    }
}

fn is_digits(value: &str) -> bool {
    !value.is_empty() && value.bytes().all(|byte| byte.is_ascii_digit())
}

#[cfg(test)]
mod tests {
    use super::{SizeTargetError::*, SizeUnit::*, *};

    #[test]
    fn uses_exact_decimal_units() {
        assert_eq!(
            SizeTarget::parse("1", Megabytes).unwrap().bytes(),
            DEFAULT_TARGET_BYTES
        );
        assert_eq!(
            SizeTarget::parse("250", Kilobytes).unwrap().bytes(),
            250_000
        );
        assert_eq!(
            SizeTarget::parse(" 0.001000 ", Kilobytes).unwrap().bytes(),
            1
        );
        assert_eq!(
            SizeTarget::parse("1.234567", Megabytes).unwrap().bytes(),
            1_234_567
        );
    }

    #[test]
    fn rejects_invalid_sizes() {
        for value in [
            "", "NaN", "-1", "+1", "1e3", "1,5", "1.", ".5", "1.2.3", "1 MB",
        ] {
            assert_eq!(
                SizeTarget::parse(value, Megabytes),
                Err(InvalidNumber),
                "{value}"
            );
        }
        assert_eq!(SizeTarget::parse("0.000", Kilobytes), Err(Zero));
        assert_eq!(SizeTarget::parse("0.0001", Kilobytes), Err(FractionalByte));
        assert_eq!(SizeTarget::from_bytes(0), Err(Zero));
    }

    #[test]
    fn checks_overflow_after_scaling_and_adding() {
        assert_eq!(
            SizeTarget::parse("18446744073709551.615", Kilobytes)
                .unwrap()
                .bytes(),
            u64::MAX
        );
        assert_eq!(
            SizeTarget::parse("18446744073709551.616", Kilobytes),
            Err(Overflow)
        );
        assert_eq!(
            SizeTarget::parse("18446744073709552", Kilobytes),
            Err(Overflow)
        );
        assert_eq!(
            SizeTarget::parse("18446744073709551616", Kilobytes),
            Err(Overflow)
        );
    }
}
