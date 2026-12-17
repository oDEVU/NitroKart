{
  description = "NITRO KART — a Mario-Kart-style 3D kart racing game in C++20 + Vulkan";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.05";
  };

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};

      # Tools needed to configure/build the project
      buildTools = with pkgs; [
        clang
        cmake
        ninja
        pkg-config
        glslang          # library (for completeness)
        nodejs           # used by tools/spv2h.cjs (SPIR-V -> C header)
      ];

      # Libraries the project links against
      libs = with pkgs; [
        vulkan-headers
        vulkan-loader
        vulkan-validation-layers
        sdl3
      ];

      # Runtime libraries that must be on LD_LIBRARY_PATH when running
      # a binary built inside the devshell (outside the nix store).
      runtimeLibs = with pkgs; [
        sdl3
        vulkan-loader
        wayland
        libX11
        libxcb
        libxkbcommon
        stdenv.cc.cc.lib
      ];
    in
    {
      devShells.${system}.default = pkgs.mkShell {
        packages = buildTools ++ libs ++ [ pkgs.glslang.bin ];

        shellHook = ''
          export LD_LIBRARY_PATH="${pkgs.lib.makeLibraryPath runtimeLibs}:''${LD_LIBRARY_PATH:-}"
          export PKG_CONFIG_PATH="${pkgs.lib.makeSearchPathOutput "dev" "lib/pkgconfig" libs}:${pkgs.lib.makeSearchPath "lib/pkgconfig" libs}:''${PKG_CONFIG_PATH:-}"
          export VK_LAYER_PATH="${pkgs.vulkan-validation-layers}/share/vulkan/explicit_layer.d:''${VK_LAYER_PATH:-}"
          echo "--------------------------------------------"
          echo " NITRO KART devshell (clang/cmake/ninja/glslang/sdl3/vulkan)"
          echo "   configure:  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo"
          echo "   build:      cmake --build build"
          echo "   run:        ./build/nitro-kart"
          echo "   test:       ./build/nitro-kart --selftest"
          echo "--------------------------------------------"
        '';
      };

      packages.${system}.default = pkgs.stdenv.mkDerivation {
        pname = "nitro-kart";
        version = "0.1.0";
        src = self;

        nativeBuildInputs = buildTools ++ [ pkgs.vulkan-validation-layers ];
        buildInputs = libs;

        configurePhase = ''
          runHook preConfigure
          cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
          runHook postConfigure
        '';

        buildPhase = ''
          runHook preBuild
          cmake --build build
          runHook postBuild
        '';

        installPhase = ''
          runHook preInstall
          mkdir -p $out/bin
          cp build/nitro-kart $out/bin/
          runHook postInstall
        '';
      };

      # Convenience: `nix run` enters the devshell and runs the game,
      # building it first if needed.
      apps.${system}.run = let
        game = pkgs.writeShellScriptBin "nitro-kart-run" ''
          set -e
          if [ ! -x build/nitro-kart ]; then
            echo "[nitro-kart] building..."
            cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo >/dev/null
            cmake --build build >/dev/null
          fi
          exec ./build/nitro-kart "$@"
        '';
      in {
        type = "app";
        program = "${game}/bin/nitro-kart-run";
      };
    };
}