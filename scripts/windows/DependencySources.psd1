@{
    BuildTools = 'https://aka.ms/vs/17/release/vs_BuildTools.exe'
    Components = @('Microsoft.Component.MSBuild', 'Microsoft.VisualStudio.Component.VC.CoreBuildTools',
        'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', 'Microsoft.VisualStudio.Component.VC.ATL')
    QtRepository = 'https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_672'
    QtPackage = 'qt.qt6.672.win64_msvc2022_64'
    QtMSBuild = @(
        'https://download.qt.io/official_releases/vsaddin/3.3.1/qt-vsaddin-msbuild-3.3.1.zip',
        'https://download.qt.io/official_releases/vsaddin/3.3.1.0/qt-vsaddin-msbuild-3.3.1.zip'
    )
    Jom = 'https://download.qt.io/official_releases/jom/jom_1_1_3.zip'
    NSIS = @{ Version='3.10'; Url='https://prdownloads.sourceforge.net/nsis/nsis-3.10-setup.exe?download'
        Sha256='4313D352E0DAFD1F22B6517126A655CAE3B444FA758D2845EDDFBE72F24F7BDD' }
    Sources = @{
        sndfile = @{ Url='https://github.com/libsndfile/libsndfile.git'; Commit='72f6af15e8f85157bd622ed45b979025828b7001'
            Header='include\sndfile.h'; ExtraHeader='include\sndfile.hh'; License='COPYING'; Dll='sndfile.dll'
            DllSha256='4e3bd2de8e1485110eaebef8e1239471f73d608773831c323bf528e05645655e'
            Exports=@('sf_open','sf_wchar_open','sf_strerror','sf_readf_float','sf_writef_float','sf_open_virtual','sf_read_int','sf_write_int','sf_close') }
        fftw = @{ Url='https://github.com/FFTW/fftw3.git'; Commit='7184fc796279cfa70e4ba62519ac2938054584e6'
            Header='api\fftw3.h'; License='COPYING'; Dll='fftw3f.dll'
            DllSha256='6c5df497751d694e9c617f4c931a7f870b64784cb1a0ef09fccc155bc86d1232'
            Exports=@('fftwf_make_planner_thread_safe','fftwf_malloc','fftwf_free','fftwf_alloc_real','fftwf_alloc_complex',
                'fftwf_plan_dft_1d','fftwf_plan_dft_r2c_1d','fftwf_plan_dft_c2r_1d','fftwf_execute','fftwf_destroy_plan') }
        muparserx = @{ Url='https://github.com/beltoforion/muparserx.git'; Commit='06b928eedaaf0306b8dc010573436d4e62fa4875' }
        tclap = @{ Url='https://github.com/mirror/tclap.git'; Commit='c7cbdcbc4d56560f73efc387d1f8cef07912f893' }
    }
}
