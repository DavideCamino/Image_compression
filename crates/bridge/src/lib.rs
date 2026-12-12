#[cxx::bridge(namespace = "image_compression")]
mod ffi {
    extern "Rust" {
        fn default_target_bytes() -> u64;
    }
}

fn default_target_bytes() -> u64 {
    image_compression_core::DEFAULT_TARGET_BYTES
}
