if { $::argc != 4 } {
    puts "ERROR: Program \"$::argv0\" requires 4 arguments!\n"
    puts "Usage: $::argv0 <xoname> <target> <xpfm_path> <device>\n"
    exit
}

set xoname    [lindex $::argv 0]
set target    [lindex $::argv 1]
set xpfm_path [lindex $::argv 2]
set device    [lindex $::argv 3]

set suffix "sum8_${target}_${device}"

source -notrace ./src/krnl_sum8/package_kernel.tcl

if {[file exists "${xoname}"]} {
    file delete -force "${xoname}"
}

package_xo -xo_path ${xoname} -kernel_name krnl_sum8_rtl -ip_directory ./packaged_kernel_${suffix} -kernel_files src/krnl_sum8/sum8_cmodel.cpp
