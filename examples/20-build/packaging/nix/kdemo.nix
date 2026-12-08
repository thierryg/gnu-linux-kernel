# SPDX-License-Identifier: BSD-3-Clause
# kdemo.nix - NixOS: an out-of-tree module is a derivation built against a
# given kernel package; the system configuration lists it in
# boot.extraModulePackages, so it is rebuilt with every kernel change
# (no DKMS at run time). NOT EXECUTED in the lab.
#
# configuration.nix:
#   boot.extraModulePackages =
#     [ (config.boot.kernelPackages.callPackage ./kdemo.nix { }) ];
#   boot.kernelModules = [ "kdemo_dkms" ];
{ lib, stdenv, kernel }:

stdenv.mkDerivation {
  pname = "kdemo_dkms";
  version = "1.0-${kernel.version}";
  src = ./kdemo_dkms-1.0;

  nativeBuildInputs = kernel.moduleBuildDependencies;
  makeFlags = kernel.makeFlags ++ [
    "-C" "${kernel.dev}/lib/modules/${kernel.modDirVersion}/build"
    "M=$(PWD)"
  ];
  buildFlags = [ "modules" ];
  installFlags = [ "INSTALL_MOD_PATH=${placeholder "out"}" ];
  installTargets = [ "modules_install" ];

  meta.license = lib.licenses.gpl2Only;
}
