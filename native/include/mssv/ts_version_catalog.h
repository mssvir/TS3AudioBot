// TSLib - A free TeamSpeak 3 and 5 client library
// Copyright (C) 2017 TSLib contributors
// Generated version records from 678462e6bf44f9ec01ca851f025d0c442e91b2af; historical data, not a verification result.
// Licensed under OSL-3.0.
#pragma once
#include <charconv>
#include <cstdint>
#include <optional>
#include <string_view>
namespace mssv::ts::catalog {
enum class ClientPlatform{Other=0,Windows,Linux,MacOs,Android,Ios};
struct Version{std::string_view version,platform;ClientPlatform platform_type;std::uint64_t build;};
struct SignedVersion{Version base;std::string_view sign;};
[[nodiscard]] inline constexpr ClientPlatform platform_type(std::string_view name)noexcept{
    if(name=="Windows")return ClientPlatform::Windows;
    if(name=="Linux")return ClientPlatform::Linux;
    if(name=="OS X"||name=="macOS")return ClientPlatform::MacOs;
    if(name=="Android")return ClientPlatform::Android;
    if(name=="iOS")return ClientPlatform::Ios;
    return ClientPlatform::Other;
}
// Returned views borrow the caller's input; signature verification is mandatory
// and performed by the supplied cryptographic verifier, never by lookup alone.
[[nodiscard]] inline std::optional<Version> parse_version(std::string_view version,std::string_view platform){
    auto b=version.find(" [Build: ");if(b==version.npos||b==0)return {};b+=9;
    auto e=version.find(']',b);if(e==version.npos||e==b)return {};
    std::uint64_t build=0;auto r=std::from_chars(version.data()+b,version.data()+e,build);
    if(r.ec!=std::errc{}||r.ptr!=version.data()+e)return {};
    return Version{version,platform,platform_type(platform),build};
}
template<class Verify>[[nodiscard]] std::optional<SignedVersion> parse_signed_version(std::string_view version,std::string_view platform,std::string_view sign,Verify&& verify){
    auto v=parse_version(version,platform);if(!v||sign.empty())return {};SignedVersion result{*v,sign};
    if(!verify(result))return {};
    return result;
}
inline constexpr SignedVersion VER_WIN_3_X_X{{"3.?.? [Build: 5680278000] DEBUG","Windows",ClientPlatform::Windows,5680278000ULL},"FaA10gndI44f19ZThYJX2OSM8ESrx9/vJ2uY+rON4enzzPsPR9kiPhsUXtMcC5szzTu6F/vLCiNNEhCr70CKCQ=="};
inline constexpr SignedVersion VER_MAC_3_X_X{{"3.?.? [Build: 5680278000]","OS X",ClientPlatform::MacOs,5680278000ULL},"SttEnjoWE8jqIM6BOHSfiZP9DGjW0EP/ajU4bdKqgGMV4aYq/kzwVA9gxbmdIzV4lbaokvXBqrRjfBHrTVh8Cg=="};
inline constexpr SignedVersion VER_LIN_3_X_X{{"3.?.? [Build: 5680278000]","Linux",ClientPlatform::Linux,5680278000ULL},"Hjd+N58Gv3ENhoKmGYy2bNRBsNNgm5kpiaQWxOj5HN2DXttG6REjymSwJtpJ8muC2gSwRuZi0R+8Laan5ts5CQ=="};
inline constexpr SignedVersion VER_IOS_3_X_X{{"3.?.? [Build: 5680278000]","iOS",ClientPlatform::Ios,5680278000ULL},"XrAf+Buq6Eb0ehEW/niFp06YX+nGGOS0Ke4MoUBzn+cX9q6G5C0A/d5XtgcNMe8r9jJgV/adIYVpsGS3pVlSAA=="};
inline constexpr SignedVersion VER_AND_3_X_X{{"3.?.? [Build: 5680278000]","Android",ClientPlatform::Android,5680278000ULL},"AWb948BY32Z7bpIyoAlQguSmxOGcmjESPceQe1DpW5IZ4+AW1KfTk2VUIYNfUPsxReDJMCtlhVKslzhR2lf0AA=="};
inline constexpr SignedVersion VER_MAC_5_0_0{{"5.0.0-beta.25 [Build: 1588064367]","macOS",ClientPlatform::MacOs,1588064367ULL},"+Y1iB58sLO38/4AI1YRUlEhXhhrbkAVbaSmOcZj0IrTmQm1eY+prEYJPQgF8StFdjWmAGmMG3ezzb0wEzRE3CQ=="};
inline constexpr SignedVersion VER_LIN_5_0_0{{"5.0.0-beta.25 [Build: 1588064367]","Linux",ClientPlatform::Linux,1588064367ULL},"L5rpK9OLT84Hgpg/NXSCwpHfrRc/JTtMa/kFfaD2rlF7c/YHiEnly/4+A9y0iowA70+5JEzyH6CBjkniiz4DAw=="};
inline constexpr SignedVersion VER_WIN_3_5_3{{"3.5.3 [Build: 1587971024]","Windows",ClientPlatform::Windows,1587971024ULL},"Kvmj7qX6wJCPI5GVT71samfmhz/bvs7M+OTXWB/JWxdQbxDe17xda7dzUWLX7pjvdJTqZmbse1HBmTxThPKvAg=="};
inline constexpr SignedVersion VER_LIN_3_5_3{{"3.5.3 [Build: 1587971024]","Linux",ClientPlatform::Linux,1587971024ULL},"59chu1YQ1W4DdVj+yJOVmwhJK7s9p9FatqIjQRxEDmIb0CcDDO/K8CrbVnBHbD67/cExJbC3PjC/o/n0pDbiCg=="};
inline constexpr SignedVersion VER_WIN_5_0_0{{"5.0.0-test.111 [Build: 1587633723]","Windows",ClientPlatform::Windows,1587633723ULL},"60DETVUkR9veo0Cc9WCV+t3r0w836CfRZTgw/sZH0LL6AwtAab8sbcYNcOBybSssn+QgZI37kdc7B9YViszgCw=="};
inline constexpr SignedVersion VER_MAC_3_5_3{{"3.5.3 [Build: 1586955962]","OS X",ClientPlatform::MacOs,1586955962ULL},"/9gsbyyJoyHW1okwykGgXrn2j29wvnEfnw6/Hvft2WS12CURxTv5L9uLuu36I5u3TzWOxyB9dEbD1FeZ201uCQ=="};
inline constexpr SignedVersion VER_WIN_3_5_2{{"3.5.2 [Build: 1585812952]","Windows",ClientPlatform::Windows,1585812952ULL},"6HIIG9j6bIUavbDFJR50Hk3hwl1j4BL/1hQS5Q4JfAS0oerwLNBbdAfXM963aOlE8yan9d/LWiXnuSKhQXAKAQ=="};
inline constexpr SignedVersion VER_MAC_3_5_2{{"3.5.2 [Build: 1585812952]","OS X",ClientPlatform::MacOs,1585812952ULL},"VhEA3HpeSCbV06Dfh5wonQ+XMuC8dG96ZXvU5HCNLvkSatAfOsDGLaQNLfbkVZVcs0Hvf9oPFgWvAseSX96rCw=="};
inline constexpr SignedVersion VER_LIN_3_5_2{{"3.5.2 [Build: 1585812952]","Linux",ClientPlatform::Linux,1585812952ULL},"Fy5GNeXUzrP5chKDWhG4G7T3jj8tjg0JkoTNRl+tgrONOWNbNf1zBD+I2LNqJREJXvaSrXcMB1pOQQrWKIXqDQ=="};
inline constexpr SignedVersion VER_WIN_3_5_1{{"3.5.1 [Build: 1584955996]","Windows",ClientPlatform::Windows,1584955996ULL},"LY20d0yqDFwknHND8FYADnvsKnq81kya6lAEnJEQ+87oN0k8KqTXMDpy/0z0yC54+B8Mo/P8kSjrpRugaVAPDA=="};
inline constexpr SignedVersion VER_MAC_3_5_1{{"3.5.1 [Build: 1584955996]","OS X",ClientPlatform::MacOs,1584955996ULL},"xk8NdgtqWPihDy1gUPGVtcLkfrl5Fd2lfigB0N7d9K0VGyCxC4ZvQOdX6kM/StTX1xulCnENp0wb+gqwjO5nBA=="};
inline constexpr SignedVersion VER_LIN_3_5_1{{"3.5.1 [Build: 1584955996]","Linux",ClientPlatform::Linux,1584955996ULL},"YtR6uJ0zzFwlAXoV1ikV8DVD9y7ka0WCh46wvALArdCBw9zaBLE7ese6Uu3U2Dmg4//ook5cNvupeOlzHcGPDQ=="};
inline constexpr SignedVersion VER_WIN_3_5_0{{"3.5.0 [Build: 1584610661]","Windows",ClientPlatform::Windows,1584610661ULL},"8um3guYdjDlKHOUZMYqt//4nT9k+SBYnAAP/9CarVp5pUXEzYaTZlflyOi6hjYIDn5cQ7gdvrKmdXLOXBJiqCA=="};
inline constexpr SignedVersion VER_MAC_3_5_0{{"3.5.0 [Build: 1584610661]","OS X",ClientPlatform::MacOs,1584610661ULL},"RZJrT/fysauFMv9ugB82ZAZN/t/MSWeJmFLu35FXx/r+3O1QZrM8rDfU5Iq/moG68hPRcc12KloOvrlVTdfiBg=="};
inline constexpr SignedVersion VER_LIN_3_5_0{{"3.5.0 [Build: 1584610661]","Linux",ClientPlatform::Linux,1584610661ULL},"kHfR/JyZ6Ah06rW/t+dFIHkOgLGFth5CCbRr9T3xfPd2gqL5CeYei47LGBjA9K9GrVVRivF0L5eo5MrxGh/QDA=="};
inline constexpr SignedVersion VER_IOS_3_5_1{{"3.5.1 [Build: 1582118844]","iOS",ClientPlatform::Ios,1582118844ULL},"3ZiKmiSA9g1xUhb67wgAPz7duV97QCoMQn4OmjqXUffVN5cvztaUhIBm0oZ8n0DEXsgx8hulbqWBFIN8QgAIBA=="};
inline constexpr SignedVersion VER_AND_3_5_0{{"3.5.0 [Build: 1582117478]","Android",ClientPlatform::Android,1582117478ULL},"vASJQFPECG2TpUh5ATsR2c/gVrvsuZ9QlMpKN51F+HnanYNH3oCSGoievQX6ACjsKH3OZihNFQZ6f5HRU/MAAg=="};
inline constexpr SignedVersion VER_IOS_3_5_0{{"3.5.0 [Build: 1574357871]","iOS",ClientPlatform::Ios,1574357871ULL},"9m9E+yrIfJKmRDvujRH5IsbHXClEbgm9zRms+iL9ikLhiM1gzIBWBVVUKFqmtpSSZDq3lnmkN9DmaC8gxhvPBw=="};
inline constexpr SignedVersion VER_WIN_3_3_2{{"3.3.2 [Build: 1566767614]","Windows",ClientPlatform::Windows,1566767614ULL},"fAjM3pPl95eGXrhFcsvCXgdI6Epr8XpafOJZlYbFws2VMllYy/4DUleSVzPuVqu/TCgrTaqb0wP+KANse3/vAw=="};
inline constexpr SignedVersion VER_MAC_3_3_2{{"3.3.2 [Build: 1566767614]","OS X",ClientPlatform::MacOs,1566767614ULL},"JiKoykMS5BExaAEMpIYB3JRH+YturPua/Q+VTQxJGRi002zni9b8ReitLaJJQt2EMcNAbDpl57um4mekqFvGBA=="};
inline constexpr SignedVersion VER_LIN_3_3_2{{"3.3.2 [Build: 1566767614]","Linux",ClientPlatform::Linux,1566767614ULL},"UhiFNnz8npgT22qkLXlZJnX3T2n+a8usv/0cTh+tgybrgsFd2WIuI3eabWCibPeU+AYeHLaeYR+x+pF4GX/NDw=="};
inline constexpr SignedVersion VER_WIN_3_3_1{{"3.3.1 [Build: 1566673023]","Windows",ClientPlatform::Windows,1566673023ULL},"utZjz6KhPiaR9zdhS3NvbLpi4oTGH/vseHd9/mUrLxYYD5JvfeeHH6nzLf8H3manoNrQnONsCcqUOvYglCotCQ=="};
inline constexpr SignedVersion VER_MAC_3_3_1{{"3.3.1 [Build: 1566673023]","OS X",ClientPlatform::MacOs,1566673023ULL},"dNpW3zyuLCNdhCJpCbaCHWob9xnHSbrRNyJgNShwAPQfyclrtarPLOiTYN9IgQbIGxTu1Yo4fra59VHzpHhaDQ=="};
inline constexpr SignedVersion VER_LIN_3_3_1{{"3.3.1 [Build: 1566673023]","Linux",ClientPlatform::Linux,1566673023ULL},"IdO00q19oqEwf9CB1R2c+2ZALMrUC6YPwTohdmD9abnDzpfDH/P/p70oDolrL+pRLoh1LjDiLtUdKRETLbeqAw=="};
inline constexpr SignedVersion VER_AND_3_3_1{{"3.3.1 [Build: 1564678999]","Android",ClientPlatform::Android,1564678999ULL},"kPqHuXEgLxpThXc5XYdvTLk+iaY0AL99jf2WJIXKBJuCJmD0pfW1Ep/zYCxU2NGsu4HIHMMXnB0d2lkr7AHiDw=="};
inline constexpr SignedVersion VER_WIN_3_3_0{{"3.3.0 [Build: 1560850141]","Windows",ClientPlatform::Windows,1560850141ULL},"v9gCHwBYJKBxLWwptMvqhj+tvWuSAz/AjcThvv/J3ZNsPeivRk4P9Y9YtalQbIRkrALQSC+qNc5wIAw4HG2cCA=="};
inline constexpr SignedVersion VER_MAC_3_3_0{{"3.3.0 [Build: 1560850141]","OS X",ClientPlatform::MacOs,1560850141ULL},"Z/UJgrYae1BsdKJfvMorW4/zIQ8E0sKBMTBI5Cm58oYE3TtCE9+1FpUE9VkqWSm3J8SMmu2+J/FpaK6pa8KaBQ=="};
inline constexpr SignedVersion VER_LIN_3_3_0{{"3.3.0 [Build: 1560850141]","Linux",ClientPlatform::Linux,1560850141ULL},"8giDUlJFDtdmzpfyngDzL3UP47C1+U1iwrzROU70MoiSeswf1oJujYeQ1bx4dD2OPxF4Avi/XgbZUQ/Y4NcDAA=="};
inline constexpr SignedVersion VER_AND_3_3_0{{"3.3.0 [Build: 1559834030]","Android",ClientPlatform::Android,1559834030ULL},"Ux59iejFFnEANHPjL4dmwUgXKhvnV7dPqjzAIqYMNs0RoF9RyhsgxEaJO72IgNt7D3yaD+4lGtYfcEFG8WDKCg=="};
inline constexpr SignedVersion VER_IOS_3_3_0{{"3.3.0 [Build: 1559144369]","iOS",ClientPlatform::Ios,1559144369ULL},"xXYmjT4t0D0Oll99yVPTsRXxJuqFr4ShKEtetow7ii6Qwkm3mkMIrg67NR8foo24bBQgcY+s1CQC88CD8WT6Bg=="};
inline constexpr SignedVersion VER_WIN_3_2_5{{"3.2.5 [Build: 1555517253]","Windows",ClientPlatform::Windows,1555517253ULL},"iyy+8G7ksPHvXb45ijQ9Kfr8TMsCc3sGRKJLiPArx7YMPu8YV4GgYzM4+MpuMQUTlNkU7w5B0od9IJ/7E4nDDQ=="};
inline constexpr SignedVersion VER_MAC_3_2_5{{"3.2.5 [Build: 1555517253]","OS X",ClientPlatform::MacOs,1555517253ULL},"xrP7+C0BjffIZf7FD21P/xYoCSTmq8nCa3w2q3McX2DlUIEjfMLAX7uepdeiNYZfspAWJmi9QIkpQCltNBwqAg=="};
inline constexpr SignedVersion VER_LIN_3_2_5{{"3.2.5 [Build: 1555517253]","Linux",ClientPlatform::Linux,1555517253ULL},"+nqAMBv2NxHYfPwHyRmleALMU/2gpiv1LAV6dmrLjNXaTS3BwLBVuysSuqHsuiK3/Xff0IRRFANz8qT1ztJqDQ=="};
inline constexpr SignedVersion VER_MAC_0_0_1{{"0.0.1 [Build: 1555082010]","OS X",ClientPlatform::MacOs,1555082010ULL},"o/GYOMVcxtE+JWFjozRjS9FJ/h35gGcPfvZkc23AlglNXI5aj6oGg3Gin3M1fLOnSOxn3TSU5WhaQtvCYZgZDg=="};
inline constexpr SignedVersion VER_WIN_0_0_1{{"0.0.1 [Build: 1555015683]","Windows",ClientPlatform::Windows,1555015683ULL},"AMnbAjVfFPOWlwcEFQjz0pokTLpjGEN7TdH6HliidbMBQXLlj9T/LmwRr+IT/ZjpY9+znSXLbVmF2+d0jLRLAA=="};
inline constexpr SignedVersion VER_AND_3_2_5{{"3.2.5 [Build: 1554991343]","Android",ClientPlatform::Android,1554991343ULL},"HkOn2tmPaY8qTNhnpZl34QkmhHJzOBVuUdeANQQoCMqDyDovii5zFJnGALyuab5/bHPl9rqy1jllmhWlm34JCA=="};
inline constexpr SignedVersion VER_LIN_0_0_1{{"0.0.1 [Build: 1550226976]","Linux",ClientPlatform::Linux,1550226976ULL},"22vWrtMv2ObaBwrQGw2CLs2LzUQJ94KoXiVuMObXf5pfoIw2MY4ZqMt8oL9CCyQBtKl6vV3CZntLrAR25ljeDw=="};
inline constexpr SignedVersion VER_IOS_3_2_3{{"3.2.3 [Build: 1538494750]","iOS",ClientPlatform::Ios,1538494750ULL},"YgRxbZGpaxVAPuC3bln8HiCdgyx8EgM37H+VCSjZnn+05+lo1w74P9LFHSVqr1NBuB5YtKNWp0xjHRbBZVJtDQ=="};
inline constexpr SignedVersion VER_WIN_3_2_3{{"3.2.3 [Build: 1538467030]","Windows",ClientPlatform::Windows,1538467030ULL},"dZ1i/CsCaAh4F7Pi2F/FfaBpdTmUuNVsAIRnqm86FUR3HhwBRn+xlmbwRF8gObgFMuwFMCLmawncFWplSILKAQ=="};
inline constexpr SignedVersion VER_MAC_3_2_3{{"3.2.3 [Build: 1538467030]","OS X",ClientPlatform::MacOs,1538467030ULL},"yr8F54NuExnwarhvcJ27f3LvDop1wqwrhyqEVvpliRKi0hLD3e+cW2mJWRkq0eDjPRQ2kzPvBst9yNH1MsuYAQ=="};
inline constexpr SignedVersion VER_LIN_3_2_3{{"3.2.3 [Build: 1538467030]","Linux",ClientPlatform::Linux,1538467030ULL},"pEBdtUvRUmczMmHZM5xmeZuiRP/Kb/H2YShNKGpaat8aPTmG5EF+zsbjUFNWW4tnt43Yard0bWDUsrJ9/mmjBQ=="};
inline constexpr SignedVersion VER_AND_3_2_4{{"3.2.4 [Build: 1537790492]","Android",ClientPlatform::Android,1537790492ULL},"cJVVnQRoUWsYSaYKWZ/sIGAAMTpnBDFu8T6shyH5o9AXWLVyu2qRmVVuyvKmMSlEVlYNtVrHIlC2AHtq3l2nDg=="};
inline constexpr SignedVersion VER_AND_3_2_3{{"3.2.3 [Build: 1537790492]","Android",ClientPlatform::Android,1537790492ULL},"qLdDfrZyNIdl1pDYtyrGbOLZK/Yi/i8PE/a7QOInsEa5/RBz+HW8EBGPvazz+lLZbHrBXyp875NyrKtLnc4dDg=="};
inline constexpr SignedVersion VER_WIN_3_2_2{{"3.2.2 [Build: 1537178465]","Windows",ClientPlatform::Windows,1537178465ULL},"LHJV3O+hoZZlKWDPKH4ZMCoPUarYWwnaUgfMP+Xdm/4sY5NYUYjkVQaU4FS4pqxii5jx6O4cFToG7ekFB53NBA=="};
inline constexpr SignedVersion VER_MAC_3_2_2{{"3.2.2 [Build: 1537178465]","OS X",ClientPlatform::MacOs,1537178465ULL},"QbSOeAPhPHgZKykNbEAlzGLZe8w+ulxcZXbk07wOBGLK/vWCfQlyIDPUK5DipGBUfRY9yJvxfUx7g9b5dU8aBw=="};
inline constexpr SignedVersion VER_LIN_3_2_2{{"3.2.2 [Build: 1537178465]","Linux",ClientPlatform::Linux,1537178465ULL},"P2NaVyWrk5AkG1KE8hTPCT6J0ql0NzLeeII4BF3WarfVjDbekqKu2sQfO7W3OSJKN3cH8w5470csP4LZ+hrkAA=="};
inline constexpr SignedVersion VER_IOS_3_2_2{{"3.2.2 [Build: 1536587534]","iOS",ClientPlatform::Ios,1536587534ULL},"4rsRo3H9Uw0kui/cQkaBiqYy8ox6/gC6jDUVktcB6I71m1TeqUYy/IYMYbNSBtv0bmKntvcA0ZU79+zoXUkSAg=="};
inline constexpr SignedVersion VER_AND_3_2_2{{"3.2.2 [Build: 1536327256]","Android",ClientPlatform::Android,1536327256ULL},"dwHJuheBuCMZlUGz2N+DeyoWokK9/ui0CCV6HE4yJ6fqjoyFIyuX9TqXho63tNKXDa0XscL1U4TOaJlgU6pWDQ=="};
inline constexpr SignedVersion VER_AND_3_2_1{{"3.2.1 [Build: 1535010120]","Android",ClientPlatform::Android,1535010120ULL},"HHlJgd/XKWFdPOR5N4n2hpsjZ3y5b+4f4x1tLk397GI+gcALWlehtQDSaxe2R975/dFcEWmHiFd9zSC3tsecDA=="};
inline constexpr SignedVersion VER_IOS_3_2_0{{"3.2.0 [Build: 1534410132]","iOS",ClientPlatform::Ios,1534410132ULL},"BIWgZdgGSu6yPwCiEDQuORaLRqV1Z17ZLcxYdLqM2hfWXiKwBOO/j5eH4IH7LGubFfDwdGcVW2RUYKATpaJAAA=="};
inline constexpr SignedVersion VER_AND_3_2_0{{"3.2.0 [Build: 1534407950]","Android",ClientPlatform::Android,1534407950ULL},"rY2Hhki/5tJZW5YyJI6S9o9zuU4IGFpONwR6JBJ3Q7Pukfj08z2brFwCmGR61RzH8IaoPxoAWXIHQoHp6fUABQ=="};
inline constexpr SignedVersion VER_WIN_3_2_1{{"3.2.1 [Build: 1534255236]","Windows",ClientPlatform::Windows,1534255236ULL},"RtNOb2UrlXwwy3lplxRilvknygxamwb3eKlRRAsG5YjrMEikStl/Sf+oJgFUFBBMSJ+q+xPx3+xfOmMxAkB8Bg=="};
inline constexpr SignedVersion VER_MAC_3_2_1{{"3.2.1 [Build: 1534255236]","OS X",ClientPlatform::MacOs,1534255236ULL},"AWbZhd8XH+s7uu5Qkb2QkdDcc9/WXfNu2iKWD+e6m2oTrOmI1Jt55SsyDTvkpBpumnWsrtR/GI2nK9HbmFhGAw=="};
inline constexpr SignedVersion VER_LIN_3_2_1{{"3.2.1 [Build: 1534255236]","Linux",ClientPlatform::Linux,1534255236ULL},"betw82OYRNjyhXDHmmUKwR6xfvyPHBMdkn+jukQKNG8PPLKOfLFb0OAMXPZxp9n8gio840gFowwA/jnbg/OMBw=="};
inline constexpr SignedVersion VER_WIN_3_2_0{{"3.2.0 [Build: 1533739581]","Windows",ClientPlatform::Windows,1533739581ULL},"TJ1XoCjQz+VxW15qiGInWf5llTBtVu+2m2ShbY0/HWTM7adLyfThq7wzSgr09Fvowibvu91nOFxTlIpPXCAVAQ=="};
inline constexpr SignedVersion VER_MAC_3_2_0{{"3.2.0 [Build: 1533739581]","OS X",ClientPlatform::MacOs,1533739581ULL},"WkySbYMiHN22ra3Y1cktHyeNikQ4fZ0K++8brc+8ImYhuzrmuzeGwL+QNaPJNty7stTNCfRUSpDzVAWz5TYQCA=="};
inline constexpr SignedVersion VER_LIN_3_2_0{{"3.2.0 [Build: 1533739581]","Linux",ClientPlatform::Linux,1533739581ULL},"Vt+iPp952TU4uKwGXY0L61mXgBNfXg+1+16fnS0snPU9fhkfOKzdPN4rBELOwJ5XzZc33KdVC8rzZGYzlQceBg=="};
inline constexpr SignedVersion VER_WIN_3_1_10{{"3.1.10 [Build: 1528537615]","Windows",ClientPlatform::Windows,1528537615ULL},"+/BWvueikGg4YkO1v2uuZB5vtJJgUZ5bL8cRfxAstfnCVdro2ja+4a+8rGUzDx8/vvTZOUVD6U95hnWb638MCQ=="};
inline constexpr SignedVersion VER_MAC_3_1_10{{"3.1.10 [Build: 1528537615]","OS X",ClientPlatform::MacOs,1528537615ULL},"AJMF6gyw5DBtzAuW7aA7YcZaLIgOHFappwzWtE+0UUMYgMjMkSZ1LewDaW3YyRDHuLG5Nb7X26VNhFNZu+ohBw=="};
inline constexpr SignedVersion VER_LIN_3_1_10{{"3.1.10 [Build: 1528537615]","Linux",ClientPlatform::Linux,1528537615ULL},"jEfjYy09JfbJPZ+W3fwqygOu8uuc5raYTGpbJ5F8dHLHpqUfvmCyJVKoXRieMNkmPzeiylsUc9/HiV+8bt8tDw=="};
inline constexpr SignedVersion VER_WIN_3_1_9{{"3.1.9 [Build: 1525442084]","Windows",ClientPlatform::Windows,1525442084ULL},"2SLjPTFXM9hQyNkeEGYIzs0fkBffyhsh5z+ZuaCcZdDfM8vgRM5lrAU6KNspFjLddcvw8cXw6gxRY73ZHsRVBg=="};
inline constexpr SignedVersion VER_MAC_3_1_9{{"3.1.9 [Build: 1525442084]","OS X",ClientPlatform::MacOs,1525442084ULL},"WVaMmYPig4eG2JUM8cMMW2MA7+IoRoPUSr74CPe7oS8TLHGjYxPr1FP88op6YsFFQrPJysWmIsnGR7BiFXjHCQ=="};
inline constexpr SignedVersion VER_LIN_3_1_9{{"3.1.9 [Build: 1525442084]","Linux",ClientPlatform::Linux,1525442084ULL},"wBcnfNU7FA0CvFeisKhywZWzmUqD6IBFbYQTveMvxWowXUjWwNHTg9tbRLQ1YgBFDdlOwV36VMX7aAMXMX2rAA=="};
inline constexpr SignedVersion VER_IOS_3_1_8{{"3.1.8 [Build: 1516887927]","iOS",ClientPlatform::Ios,1516887927ULL},"pdWyIOpTWECIdA2NExrjqY1a7Q0alFyU7MgiDJYdiUXAspusOHwMIcfKm7oAh+Ty2gcgVgOh8wAPyZcKFKYXBA=="};
inline constexpr SignedVersion VER_AND_3_1_8{{"3.1.8 [Build: 1516865456]","Android",ClientPlatform::Android,1516865456ULL},"sG/qsKb9iZpBRXFSYY2Tuq7ZLUKHcmgA/6Qe/cx35L3risqoH4aGkPkDicuKtaQi8Ikh4IrQz6xe7V49M+8VBg=="};
inline constexpr SignedVersion VER_WIN_3_1_8{{"3.1.8 [Build: 1516614607]","Windows",ClientPlatform::Windows,1516614607ULL},"gDEgQf/BiOQZdAheKccM1XWcMUj2OUQqt75oFuvF2c0MQMXyv88cZQdUuckKbcBRp7RpmLInto4PIgd7mPO7BQ=="};
inline constexpr SignedVersion VER_MAC_3_1_8{{"3.1.8 [Build: 1516614607]","OS X",ClientPlatform::MacOs,1516614607ULL},"93J+FDUbtRjonzFnQpGdgN6+o4jwI2M65zEKftQILCdZlGHGfc7z5Z9+TM6nU0/pnPgTqvKmaw9WYPsh88iCCA=="};
inline constexpr SignedVersion VER_LIN_3_1_8{{"3.1.8 [Build: 1516614607]","Linux",ClientPlatform::Linux,1516614607ULL},"LJ5q+KWT4KwBX7oR/9j9A12hBrq5ds5ony99f9kepNmqFskhT7gfB51bAJNgAMOzXVCeaItNmc10F2wUNktqCw=="};
inline constexpr SignedVersion VER_WIN_3_1_7{{"3.1.7 [Build: 1513163251]","Windows",ClientPlatform::Windows,1513163251ULL},"tdNngCAZ1ImAf7BxJzO4RXv5nBRsUERsrSOnMKVUFNQg6BS4Bzag0RFgLVzs2DRj19AC8+q5cXgH+5Ms50mTCA=="};
inline constexpr SignedVersion VER_MAC_3_1_7{{"3.1.7 [Build: 1513163251]","OS X",ClientPlatform::MacOs,1513163251ULL},"41eIdGPhullYi9ofXewHPXf232ZbepovkYsmR3Kc4CPlA5d/K599m5BZYBYwSz1/YfKvbTzzg0VE0FRbhcZmBQ=="};
inline constexpr SignedVersion VER_LIN_3_1_7{{"3.1.7 [Build: 1513163251]","Linux",ClientPlatform::Linux,1513163251ULL},"/j5TZqPuOU8yMYPdGehvijYvU74KefRrKO5sgTUrkpeslNFiy4XfU7quKW0diLHQoPQn1t3KArdfzOAMk8dlAg=="};
inline constexpr SignedVersion VER_AND_3_1_7{{"3.1.7 [Build: 1512665843]","Android",ClientPlatform::Android,1512665843ULL},"J04O7RCgM3ZlecpZz5H8IgWggyCJQB5KG4/MEEB5/mrW6XJEK4J5IpU3jKztkvy54B8Nrj9tbwMaRujZfILSAg=="};
inline constexpr SignedVersion VER_IOS_3_1_6{{"3.1.6 [Build: 1502881949]","iOS",ClientPlatform::Ios,1502881949ULL},"DXVaZKOza0ivNdKG66VPD/g+TYwio6XmJlCfralcUIpJuh3PI4ZgAnjxzXONzTmgFm0O/rb2iN/vvxIYwhcqAQ=="};
inline constexpr SignedVersion VER_WIN_3_1_6{{"3.1.6 [Build: 1502873983]","Windows",ClientPlatform::Windows,1502873983ULL},"73fB82Jt1lmIRHKBFaE8h1JKPGFbnt6/yrXOHwTS93Oo7Adx1usY5TzNg+8BKy9nmmA2FEBnRmz5cRfXDghnBA=="};
inline constexpr SignedVersion VER_MAC_3_1_6{{"3.1.6 [Build: 1502873983]","OS X",ClientPlatform::MacOs,1502873983ULL},"ELteM70OI6OkQ6hjOr1m1ZXxDtOeCI7pqO2ce7+Sw7CoUgKlqxreTKVSlHpD7XfCEuqo3AdNfxWUNAaBci3DDA=="};
inline constexpr SignedVersion VER_LIN_3_1_6{{"3.1.6 [Build: 1502873983]","Linux",ClientPlatform::Linux,1502873983ULL},"o+l92HKfiUF+THx2rBsuNjj/S1QpxG1fd5o3Q7qtWxkviR3LI3JeWyc26eTmoQoMTgI3jjHV7dCwHsK1BVu6Aw=="};
inline constexpr SignedVersion VER_AND_3_1_6{{"3.1.6 [Build: 1502275280]","Android",ClientPlatform::Android,1502275280ULL},"sEg1lt9N9lck/Kub6/N6kffI28dEsTrybGLsLc/MeWWfZ/t3EoVwwqCcBxEbUZyszx1htnbnWbd/dYBcrjSCCw=="};
inline constexpr SignedVersion VER_WIN_3_1_5{{"3.1.5 [Build: 1500537355]","Windows",ClientPlatform::Windows,1500537355ULL},"O9WqHB9oX0qe9AXIYmJm0+mzl6VLxNvrGF0lGlovLaig5MXUIwd6T00NkCj62OkBbzM3eECs9FUuJk7N8V0dCg=="};
inline constexpr SignedVersion VER_MAC_3_1_5{{"3.1.5 [Build: 1500537355]","OS X",ClientPlatform::MacOs,1500537355ULL},"oiS3ROFEy4r7zhkmCuj4cro2kIwntHNpuTFpFB+zV+AkfwX3Y2F51/JJPWG0J63tPR82n3ot/JiDkJqPKBJpDg=="};
inline constexpr SignedVersion VER_LIN_3_1_5{{"3.1.5 [Build: 1500537355]","Linux",ClientPlatform::Linux,1500537355ULL},"Ea/9gUeh5HuXyiOZ+gRDPOn0rDHzXDVSYB70qy/BtczJPZn/0dDwQgRAF7/W6vHcaH67j+IF9AtUpuDCA6yzBw=="};
inline constexpr SignedVersion VER_WIN_3_1_4_2{{"3.1.4.2 [Build: 1498644101]","Windows",ClientPlatform::Windows,1498644101ULL},"WtscrpvJG13kbF6aoVzsGwQuE/WwR1b8++ydDc8IpmiXLw+zFC6zFUvLinOeE0zZgh2Hs5Amp3DZoPJSynOWBg=="};
inline constexpr SignedVersion VER_MAC_3_1_4_2{{"3.1.4.2 [Build: 1498644101]","OS X",ClientPlatform::MacOs,1498644101ULL},"MMVozpqhiRqPHFu+skm8ftODA2waeWJx2trAx205schgiJMz+H4KOLfoa92Fjrn8kAQZxpA3krUro/iBpJYkBw=="};
inline constexpr SignedVersion VER_LIN_3_1_4_2{{"3.1.4.2 [Build: 1498644101]","Linux",ClientPlatform::Linux,1498644101ULL},"Rv3SzHDwLIkuUqySQhn279jf2b7PPzCQH2q53zHWH5qyFL/Qw4m/n7ZrXEF46/sUSpOPFPYjfKMKcN/9IRCoCQ=="};
inline constexpr SignedVersion VER_AND_3_1_3_1{{"3.1.3.1 [Build: 1493128735]","Android",ClientPlatform::Android,1493128735ULL},"Me2oMSfwCsCCGsBtgDTy+TCidslmK66JxQVR2qFsKv0v6izk6o7jzuPIFdL8Fo4rVegdCyuXPbzmOPe9j71YCQ=="};
inline constexpr SignedVersion VER_WIN_3_1_4{{"3.1.4 [Build: 1491993378]","Windows",ClientPlatform::Windows,1491993378ULL},"rwdyEwnJCzbVfNCqbxMrRyhL5BSYqYSzKQkeZ6m5KImc1F8VB8wEkwwwyxoG7SimC/sxIyy4h27CjBFP6rcgBQ=="};
inline constexpr SignedVersion VER_MAC_3_1_4{{"3.1.4 [Build: 1491993378]","OS X",ClientPlatform::MacOs,1491993378ULL},"JSg4RcthTCvJUSXTLhrmdPt1592Nk1lG9AuXg+yIyOBL6tlb030+hXniu/QrI2NeNHAMYxTJgZyi+rTnu6sFCQ=="};
inline constexpr SignedVersion VER_LIN_3_1_4{{"3.1.4 [Build: 1491993378]","Linux",ClientPlatform::Linux,1491993378ULL},"wJPx0S2Q2S8EgSEpZhu+Yp80d6xVQDX5u9DYgm7XxI7sh7gJIoBbdaE5cfjwR2UN6XFyV+V/2AV4stB3CxtgCQ=="};
inline constexpr SignedVersion VER_IOS_3_1_2{{"3.1.2 [Build: 1490291439]","iOS",ClientPlatform::Ios,1490291439ULL},"mTC8yRgh04oHF3jKleXVy5324ysJKp2LQIUhWh85MXqPTjh9CD0pgiUIoTuCzDQTNutAzRefcLVwniaIhNCnAw=="};
inline constexpr SignedVersion VER_WIN_3_1_3{{"3.1.3 [Build: 1490279472]","Windows",ClientPlatform::Windows,1490279472ULL},"7RPY2bzJmMdgVX24VuKD3lTnYYb6yHWqfn2x21tFOjXL9q+2t7tU9Vy8Bh5/IpeiqklUHTWc23mWpYOCoW9eCA=="};
inline constexpr SignedVersion VER_LIN_3_1_3{{"3.1.3 [Build: 1490279472]","Linux",ClientPlatform::Linux,1490279472ULL},"Y1M2TQvKLGmUSP4YPuTBQOeUxmF+jaqazFXuN4v2gOKP8QmxyYOsg9PsG9z7SFYQkgneQxs8QdzC+IGo0bOWBQ=="};
inline constexpr SignedVersion VER_WIN_3_1_2{{"3.1.2 [Build: 1489662774]","Windows",ClientPlatform::Windows,1489662774ULL},"5Aaj21gGFtrjW9424ezfLa1SMQBpZvgQgcJLZmrLoNMe4XebBPV2s8rxEDAIodfFpruLxLFbFpH63A/BGnJyDw=="};
inline constexpr SignedVersion VER_MAC_3_1_2{{"3.1.2 [Build: 1489662774]","OS X",ClientPlatform::MacOs,1489662774ULL},"571chpoaq6bxLisThXfiU3zB7pU0NOmH/Qso8ABTR0TXmcK9Y16pYwmPFs/d7fmcHVeI3xSM4dbgzKjRSB61Dg=="};
inline constexpr SignedVersion VER_LIN_3_1_2{{"3.1.2 [Build: 1489662774]","Linux",ClientPlatform::Linux,1489662774ULL},"W9TgKEviDgWvrQErw8vaoQcPboaUx8xRL5MPoQzlur9eO2yseHgvzkpWGYqSQyCI+ptcCpTHaXRFym0imKnfBA=="};
inline constexpr SignedVersion VER_WIN_3_1_1_1{{"3.1.1.1 [Build: 1487668590]","Windows",ClientPlatform::Windows,1487668590ULL},"CchjMitGiVGfRlGph0D1mDjOCJCnkVxR/WuYvNHdPyeQUCncRWML8jYxYfnhRF6CzViwYRnsmZkN+W5oenB2CQ=="};
inline constexpr SignedVersion VER_MAC_3_1_1_1{{"3.1.1.1 [Build: 1487668590]","OS X",ClientPlatform::MacOs,1487668590ULL},"WrETtyinA18FGhiDC458SwfGDozCnM+euEDmCeyC1YgQnfaEC49FtoVAbw2fry/daonzgxmyNBymVHhoUX5iDA=="};
inline constexpr SignedVersion VER_LIN_3_1_1_1{{"3.1.1.1 [Build: 1487668590]","Linux",ClientPlatform::Linux,1487668590ULL},"0B4RK2WOu5w39+CLznQtaexYeNqqBwU9YHBvSLw3bu+OAne8XtFc2NJzepjynrxwc1/xsmrm8uEZJzqzF+TcAg=="};
inline constexpr SignedVersion VER_WIN_3_1_1{{"3.1.1 [Build: 1486712038]","Windows",ClientPlatform::Windows,1486712038ULL},"sryyx++NhRWKDAo+Tnwv9N+IrOaQBP0XjjDszY0BBv0YIMr4jmdHtgrwzWkUqhU7kfql7qBWIhlb/r0l1ZHeBw=="};
inline constexpr SignedVersion VER_LIN_3_1_1{{"3.1.1 [Build: 1486712038]","Linux",ClientPlatform::Linux,1486712038ULL},"umeERdZkG9pS3oeJTirnYK9Q947j8lVlszz2VXBPcjhQrsiKFM6lIkbj3K2HSqA/hJ+sUOcuZgo880PmU6ZdCw=="};
inline constexpr SignedVersion VER_WIN_3_1_0_1{{"3.1.0.1 [Build: 1484223040]","Windows",ClientPlatform::Windows,1484223040ULL},"oaaorJ4co/sS2m5JT5oRiu9AieW6kfFY+RENqPfp26iP4pbWbf9GcZj+JhDA+/JyLpfueCcSulZSRRbash2JCw=="};
inline constexpr SignedVersion VER_LIN_3_1_0_1{{"3.1.0.1 [Build: 1484223040]","Linux",ClientPlatform::Linux,1484223040ULL},"xWfxm14Vw53mTMHuzeaIM428KkoI/2wuoR4O2TIuy2Q7ZpwaN48vG0rMJbUQNVycP8rRHg+bIGuFiJai8f5dDg=="};
inline constexpr SignedVersion VER_AND_3_1_0{{"3.1.0 [Build: 1481889010]","Android",ClientPlatform::Android,1481889010ULL},"eH8svg9XpltTbw+UYkQ4ixfqpbEAhwO9nmDDUWuI11swEU3Ye5HKGlFv70LxHZSgYlEqEH/N1J9U4ygptbPIDg=="};
inline constexpr SignedVersion VER_WIN_3_1{{"3.1 [Build: 1481795005]","Windows",ClientPlatform::Windows,1481795005ULL},"3TpZZM0V+PKHELFnsfRPoKjEFfvfHUL/6mUP5LHbI3nvmdOjRqEEKi4ndXZG6OpWOKQ3VeadHDH0KBfD8EI2Cg=="};
inline constexpr SignedVersion VER_LIN_3_1{{"3.1 [Build: 1481795005]","Linux",ClientPlatform::Linux,1481795005ULL},"xpJQcdaIImbctnJw0PnLQOIZBcmN+HDGcjxoIW8So7SSdSYLyUI5lAECWaCewbYmNKqaO85YqXPiNXfOBM5fBA=="};
inline constexpr SignedVersion VER_IOS_3_1{{"3.1 [Build: 1481641346]","iOS",ClientPlatform::Ios,1481641346ULL},"SDH0QNTA1wDQdfIU0HbcRugD3qkkPHnvlSq/IeW/I4A2myFQnDbzm8ilEGR0vOU4NoTae8CH5XsBmRqwyPIeBA=="};
inline constexpr SignedVersion VER_WIN_3_0_19_4{{"3.0.19.4 [Build: 1468491418]","Windows",ClientPlatform::Windows,1468491418ULL},"ldWL49uDKC3N9uxdgWRMTOzUuiG1nBqUiOa+Nal5HvdxJiN4fsTnmmPo5tvglN7WqoVoFfuuKuYq1LzodtEtCg=="};
inline constexpr SignedVersion VER_MAC_3_0_19_4{{"3.0.19.4 [Build: 1468491418]","OS X",ClientPlatform::MacOs,1468491418ULL},"Pvcizdk3HRQMzTLt7goUYBmmS5nbAS1g2E6HIypLU+9eXTqGTBLim0UUtKc0s867TFHbK91GroDrTtv0aMUGAw=="};
inline constexpr SignedVersion VER_LIN_3_0_19_4{{"3.0.19.4 [Build: 1468491418]","Linux",ClientPlatform::Linux,1468491418ULL},"jvhhk75EV3nCGeewx4Y5zZmiZSN07q5ByKZ9Wlmg85aAbnw7c1jKq5/Iq0zY6dfGwCEwuKod0I5lQcVLf2NTCg=="};
inline constexpr SignedVersion VER_WIN_3_0_19_3{{"3.0.19.3 [Build: 1466672534]","Windows",ClientPlatform::Windows,1466672534ULL},"a1OYzvM18mrmfUQBUgxYBxYz2DUU6y5k3/mEL6FurzU0y97Bd1FL7+PRpcHyPkg4R+kKAFZ1nhyzbgkGphDWDg=="};
inline constexpr SignedVersion VER_WIN_3_0_19_2{{"3.0.19.2 [Build: 1466597785]","Windows",ClientPlatform::Windows,1466597785ULL},"sDOzu7rCGb7kBID2WbBk35DjPijKkXzujnsAtLhXxhkQ+am0JlDOpuU1ISHhq9gCl/Qo0dzc723o0AIPI+yoCQ=="};
inline constexpr SignedVersion VER_WIN_3_0_20{{"3.0.20 [Build: 1465542546]","Windows",ClientPlatform::Windows,1465542546ULL},"vDK31sOwOvDpTXgqAJzmR1NzeUeSDG9dLMgIz5LCX+KpDSVD/qU60mzScz9tuc9AsLyrL8DxHpDDO3eQD+hYCA=="};
inline constexpr SignedVersion VER_AND_3_0_23{{"3.0.23 [Build: 1463662487]","Android",ClientPlatform::Android,1463662487ULL},"RN+cwFI+jSHJEhggucIuUyEteWNVFy4iw0QDp3qn2UzfopypFVE9BPZqJjBUGeoCN7Q/SfYL4RNIRzJEQaZUCA=="};
inline constexpr SignedVersion VER_WIN_3_0_19_1{{"3.0.19.1 [Build: 1461588969]","Windows",ClientPlatform::Windows,1461588969ULL},"KYo52MA89dowkYpFU1KixgHngjbJ6F2Yi++5tbaqBlBpz9YikX2gI3sqmU1kP1ghsKCLKM7o0patDH1hv9bmAg=="};
inline constexpr SignedVersion VER_MAC_3_0_19_1{{"3.0.19.1 [Build: 1461588969]","OS X",ClientPlatform::MacOs,1461588969ULL},"J4cWj2v28tC/8uRqXB1nnAQPfFngOFE/E4Yx7uKMY+Cb8csFrhsJW4J8i+t3dpvZeMJ0BJnB0a/dZ1iL4zh1Dw=="};
inline constexpr SignedVersion VER_WIN_3_0_19{{"3.0.19 [Build: 1459504131]","Windows",ClientPlatform::Windows,1459504131ULL},"JoHyZHF4k/a3+QH1zPNSEzc40487fzbpssyRZtoWB5kbQorAJgwlpcScA08J4vjGoUbdaTZsT0vCw56wo/Q9Ag=="};
inline constexpr SignedVersion VER_LIN_3_0_19{{"3.0.19 [Build: 1459504131]","Linux",ClientPlatform::Linux,1459504131ULL},"48s6oiT+4yKVJPsEzbPUZ2L2LqrKJ0bixxVmTFjS5f5EsfDFbD8bl7t3V+OQd84bgN7t8W80B/fjEW45IszpAg=="};
inline constexpr SignedVersion VER_AND_3_0_21{{"3.0.21 [Build: 1449476724]","Android",ClientPlatform::Android,1449476724ULL},"X/xPOfXLC8ycGeWMlBc5zbyjQdBj7gYFVaSfG95gcZLoNijUaWDkB8DiqBfDvmef2JgmF8YdKTdmwjUm2n5MCw=="};
inline constexpr SignedVersion VER_AND_3_0_20_2{{"3.0.20.2 [Build: 1445517273]","Android",ClientPlatform::Android,1445517273ULL},"fp6DjpIL/GlTmI3o2QEhwnXUj/pY7OFvZVPbtFBizI2Rloqm+8i0jG8Iwk05ZBn1bDOF6acPzHjBwZgl8CeWAg=="};
inline constexpr SignedVersion VER_IOS_3_0_18_2{{"3.0.18.2 [Build: 1445516611]","iOS",ClientPlatform::Ios,1445516611ULL},"TEC965pHLJhoiNA2N95xBjQfh2n6uasS3BRFraucFv/+WgAKCKeoUYb3tu6feO5zvTEEiH6YCsedQdhbU1FFCw=="};
inline constexpr SignedVersion VER_WIN_3_0_18_2{{"3.0.18.2 [Build: 1445512488]","Windows",ClientPlatform::Windows,1445512488ULL},"F0hY25Dtja0wcU6dzC39rNuYbhnDAbIwPHC3VO9Oicf13kUY2I2g6scPZ3p195Cw9gUYdBIRYm8ucHEhtSeWCw=="};
inline constexpr SignedVersion VER_MAC_3_0_18_2{{"3.0.18.2 [Build: 1445512488]","OS X",ClientPlatform::MacOs,1445512488ULL},"hRZrg1T+25VXJffJoM9hV1qPe90HHrjbuHJM4SOj2QIasS+5bFSgzZ50/zus7Yzj8ZUovPWwn7B7WwdyiU29BQ=="};
inline constexpr SignedVersion VER_LIN_3_0_18_2{{"3.0.18.2 [Build: 1445512488]","Linux",ClientPlatform::Linux,1445512488ULL},"W9sU8xDfWZ+eQryTdNxXVXM5Ak81wJpYKDLOiJoJUuEXoxcPnKBWpTr5JPrUzheQvkUYUIJf6WzgGAG2B7GYCg=="};
inline constexpr SignedVersion VER_WIN_3_0_18_1{{"3.0.18.1 [Build: 1444491275]","Windows",ClientPlatform::Windows,1444491275ULL},"xqfa3CUd2GFiTqjJWYzcu9ZbxVVLng8qIMKlVxMqWdiM8JrTRiXBAaTBDd8Xc+flVe+rGSIOZTkXRsz1rqjiAA=="};
inline constexpr SignedVersion VER_WIN_3_0_18{{"3.0.18 [Build: 1442998335]","Windows",ClientPlatform::Windows,1442998335ULL},"vUgm8mJoeVLBG6qB2HcYF7YNG4D+H/4edILaZbHze2Unua6mrBvNmbtRkRtmRyDZSd7sVQHMApinRDgGT1mUBw=="};
inline constexpr SignedVersion VER_WIN_3_0_17{{"3.0.17 [Build: 1438673913]","Windows",ClientPlatform::Windows,1438673913ULL},"znDjHvCgmQF/jQKTK49X8tnXqF7AGXfS2XYcogww4XxNTBxp2tf1aFc/jgboKco9EuVa0ku2cf/xg9wW3Cm7AQ=="};
inline constexpr SignedVersion VER_WIN_3_0_16{{"3.0.16 [Build: 1407159763]","Windows",ClientPlatform::Windows,1407159763ULL},"Y1DuQGXo/8/rYznEGyeQHgpvZMuiCH4FYm4QVyAgLYyMpNpc/LM7XetVWhDQxGsNejkN/2olI7GVJkt4X+ooDg=="};
inline constexpr SignedVersion VER_MAC_3_0_16{{"3.0.16 [Build: 1407159763]","OS X",ClientPlatform::MacOs,1407159763ULL},"vLAH2cYjkF/3sQCgr/zSmtffXcH2flI2vOnUP3uNIDSm8gKO61Q2hOdQaUzXE1yekLSMx2E9RYz+OQjQ868KAw=="};
inline constexpr SignedVersion VER_LIN_3_0_16{{"3.0.16 [Build: 1407159763]","Linux",ClientPlatform::Linux,1407159763ULL},"8776GitHAgkFPfOLxEh5x+Luuh4NrYPEJUdsUzNKndcAuWMYjwQTZkmeZOeG/swdn/p2Cg2pRfZfsIFSOAUWCQ=="};
inline constexpr SignedVersion VER_WIN_3_0_15_1{{"3.0.15.1 [Build: 1405341092]","Windows",ClientPlatform::Windows,1405341092ULL},"b+hr0KQWOVW2WEn49BmNb08R9zimsJcThm2gEeF7EAgRUeUDYzeplh5HrHmda0ftbbnrzWV33U/GOo2LAs/rAg=="};
inline constexpr SignedVersion VER_WIN_3_0_15{{"3.0.15 [Build: 1403250090]","Windows",ClientPlatform::Windows,1403250090ULL},"FKKAHPwV1swKwH6mqHqdcGuYm8o5mZw4WreBxJrQjOprC3NXXcJviPe0p7EZPI810HOWMfmQRUgFpggoRL8kAQ=="};
inline constexpr SignedVersion VER_WIN_3_0_14{{"3.0.14 [Build: 1394624943]","Windows",ClientPlatform::Windows,1394624943ULL},"F0WIO9sBVzG893AtX2Jfd98cH6yZPAnfMBNvBlQbAIfvfyiq+cbjZ31AUngEjq7UPIYdnYSsdRX9hczwdBrKAQ=="};
inline constexpr SignedVersion VER_WIN_3_0_13_1{{"3.0.13.1 [Build: 1382530211]","Windows",ClientPlatform::Windows,1382530211ULL},"bCIfLPUgTM6C0kNkesvhcxaDPvV9h6qLbYVy9cQVSP5lzaYebZaeDzAOOHsdjKcRTa6LU1oHEdz9D/d+2gxJCw=="};
inline constexpr SignedVersion VER_MAC_3_0_13_1{{"3.0.13.1 [Build: 1382530211]","OS X",ClientPlatform::MacOs,1382530211ULL},"0KNdNcf2zmYUV7JzfKlXdM0Y6/dv9LOlETE8h2mTxq0YitdbZSObUdAJvrdiKX0LH2QP4h3QF2JeXyzjRSQTCw=="};
inline constexpr SignedVersion VER_AND_3_0_13{{"3.0.13 [Build: 1380616389]","Android",ClientPlatform::Android,1380616389ULL},"04JRo/B0zh54n18a61qWr3qFUrEVQeEiy7dyIEVhCLMwY8QJwk7kwG7GQKSxnr0rmRfTzD7iDXMUWlcwgkc/Cg=="};
inline constexpr SignedVersion VER_WIN_3_0_13{{"3.0.13 [Build: 1380283653]","Windows",ClientPlatform::Windows,1380283653ULL},"7dA+6EbVyMevol4gE3/Cu1WonRjqu1C6pTWF+txApbaiTgKtZ/ky+NVxluPkSDnCxXN1pOR4uGdF6B7LUqQgDQ=="};
inline constexpr SignedVersion VER_WIN_3_0_12{{"3.0.12 [Build: 1378715177]","Windows",ClientPlatform::Windows,1378715177ULL},"x6wFA5xqjenf6kbAh36IC4CkrbT8/uSBpgjM9juSt9oxGCXLqHOC2oaYlB1zZSJZjT4sOrnp0M+uOdVjYCzLCg=="};
inline constexpr SignedVersion VER_WIN_3_0_11_1{{"3.0.11.1 [Build: 1375773286]","Windows",ClientPlatform::Windows,1375773286ULL},"Qfvcn4uQmKETDsD4LbtdbZR8rDetJ26Z/bVbu5SZJjMjGlYEMSbJnR4PtOBshdMSEwEsAJf1G+5tjx+onm2fDA=="};
inline constexpr SignedVersion VER_MAC_3_0_11_1{{"3.0.11.1 [Build: 1375773286]","OS X",ClientPlatform::MacOs,1375773286ULL},"BngQ1112epNzhND5v7uDdbClbP9dSWczXKxvi1iRQo+xWt7WLYKJu/05MrW/CtPVtKwlT4PnbfI0Trvw+HvUCA=="};
inline constexpr SignedVersion VER_LIN_3_0_11_1{{"3.0.11.1 [Build: 1375773286]","Linux",ClientPlatform::Linux,1375773286ULL},"JMTTCSHw+ibyhqCDCWRgby/oJ5uAYHk0/QOwqqI5rNHCKTkb+ce6N+4J38WXAnRmtcEaMb0s30s3ipQBokrqDw=="};
inline constexpr SignedVersion VER_WIN_3_0_11{{"3.0.11 [Build: 1375083581]","Windows",ClientPlatform::Windows,1375083581ULL},"54wPDkfv0kT56UE0lv/LFkFJObH+Q4Irmo4Brfz1EcvjVhj8hJ+RCHcVTZsdKU2XvVvh+VLJpURulEHsAOsyBw=="};
} // namespace mssv::ts::catalog
