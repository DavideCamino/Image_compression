fn main() {
    cxx_build::bridge("src/lib.rs")
        .std("c++17")
        .compile("image-compression-cxx");
    println!("cargo:rerun-if-changed=build.rs");
}
