@{
    BuildTools = 'https://aka.ms/vs/17/release/vs_BuildTools.exe'
    Components = @('Microsoft.Component.MSBuild', 'Microsoft.VisualStudio.Component.VC.CoreBuildTools',
        'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', 'Microsoft.VisualStudio.Component.VC.ATL')
    # SHA-256 values published in the official .mirrorlist for each URL.
    QtBase = @{
        Url='https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_672/qt.qt6.672.win64_msvc2019_64/6.7.2-0-202406110335qtbase-Windows-Windows_10_22H2-MSVC2019-Windows-Windows_10_22H2-X86_64.7z'
        Sha256='84f0eb50d49e9b0941087ead435be9ec7beff74b0c4301261cadc44547100e01'
    }
    QtTools = @{
        Url='https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_672/qt.qt6.672.win64_msvc2019_64/6.7.2-0-202406110335qttools-Windows-Windows_10_22H2-MSVC2019-Windows-Windows_10_22H2-X86_64.7z'
        Sha256='77f4f5bdfaa764a65622a01425b0ae9f1c5a3f3b8699ac4cbe74223f451cea14'
    }
    QtDeclarative = @{
        Url='https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_672/qt.qt6.672.win64_msvc2019_64/6.7.2-0-202406110335qtdeclarative-Windows-Windows_10_22H2-MSVC2019-Windows-Windows_10_22H2-X86_64.7z'
        Sha256='0b2488aa01798d6f224498acf0139527f5ae11c632ffdbb8c14dcb8659ac2fa0'
    }
    QtMSBuild = @{
        Url='https://download.qt.io/official_releases/vsaddin/3.3.1/qt-vsaddin-msbuild-3.3.1.zip'
        Sha256='fb3c9396dadba1bfcf69a5c0001935049c9a62f6a468e75e87844497bb358338'
    }
    Jom = @{
        Url='https://download.qt.io/official_releases/jom/jom_1_1_3.zip'
        Sha256='128fdd846fe24f8594eed37d1d8929a0ea78df563537c0c1b1861a635013fff8'
    }
    # Official SourceForge mirrors for the NSIS 3.10 release file.
    NSIS = @{ Version='3.10'; Urls=@(
        'https://prdownloads.sourceforge.net/nsis/nsis-3.10-setup.exe?download',
        'https://pilotfiber.dl.sourceforge.net/project/nsis/NSIS%203/3.10/nsis-3.10-setup.exe',
        'https://netix.dl.sourceforge.net/project/nsis/NSIS%203/3.10/nsis-3.10-setup.exe'
    ); Sha256='4313D352E0DAFD1F22B6517126A655CAE3B444FA758D2845EDDFBE72F24F7BDD' }
    # Official Wiki attachments. No independently verified SHA-256 is available here.
    NSISPlugins = @{
        NSISpcre = 'https://nsis.sourceforge.io/mediawiki/images/4/48/NSISpcre.zip'
        AccessControl = 'https://nsis.sourceforge.io/mediawiki/images/4/4a/AccessControl.zip'
        nsArray = 'https://nsis.sourceforge.io/mediawiki/images/9/97/NsArray.zip'
    }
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
