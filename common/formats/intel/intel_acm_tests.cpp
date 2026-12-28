/* intel_acm_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Intel's authenticated code modules.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../compression/tiano.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "intel_acm.h"
#include "intel_fit.h"

namespace {

TEST_SUITE_BEGIN("intel_acm");

// The signatures of the modules of signedAcm, made with the published test key of manifestKeyModulus: those of
// version 0.0 with the exponent 17 and the hash alone, which is SHA-256 or SHA-1, those of 3.0, 4.0 and 5.4 with
// the exponent 65537. Big-endian
static const char* acmSignatureBareSha256 = "9DAFEF4B0DC7C2C2F1AA23A517F621399BEEDE5383AEA7CF1633C56A2F177640"
                                            "5C589681B6D8B46887095A8FD2383D9D41FD393B217107024125910C45C513A9"
                                            "60684C688A5CAF13855F4F30103131D7EE23322517B6DD875053D98467199954"
                                            "22A3D2E861E5890D01FEBB237E3A1DDABB860C6FB7AF3E41D5797FD3D31C8CF7"
                                            "027C98A225692FBBF68DB9388E9CE8B94FF71A6F1528E5AE319EDE794D7A4C1A"
                                            "4CAEF95B9EECCD6BDEE6DD2D3A02306C125E27660BC178D54BD7F418E7357E5A"
                                            "8DA606D0C1F29FF121478658D2034C06CA3FC1827F19662C8C97601266DF951F"
                                            "4254505F955AE4065742FF8EC024563844A7487314245B4951F54318462C9AAF";
static const char* acmSignatureBareSha1 = "5E7322ABA099C256524CD41B490E2CB739E5D95FB3A63CA3185D57D5219267BE"
                                          "28DE33ED5F5A26EA3AD3FD8C50A5491E4968EB2454BD904B18ABF98113FE01FE"
                                          "5149D69B29A327C2F71D4CD50EB83F77D2B24AB1149D9FDA8AAF7FACF99CEE86"
                                          "3DBDCCC0524D90DD2322B0F0EEEACD65D630E77BB4A995F37C3270E9AE308BF1"
                                          "3AC60B6D1EF9F3D6277CE5ACC6B00DD529EC6271AEACE89BC9E3A02AE44DAFDF"
                                          "7A118D6F2CAD61ECE71DB13DEE9007852561245A8369D1DD81B52BA0BFBCE059"
                                          "D47E4F2C563C1215E91BCF774C8D95E2141105CCF43B37ECC3DE1E0A6B058EDB"
                                          "3A80EEFF981A4CB0AE1C43B1FAA17F8685656362964EACD183D88BD92D4DB0E1";
static const char* acmSignaturePkcs1Sha256 = "9E13E415960D84AC4345B96DDA857CCD1F850D9053CC778A3B73387E05F783F2"
                                             "609E6AD1FE524FF41B167D29C63583C598EA5081879C57AFF356D89141DA2692"
                                             "28B48ECA39C205A8138B19D31A5502E78F0F4504303674BE5F0A7B6B45BA2294"
                                             "F7742D77D93332F6C25A0314167B40C09FA46905FE7A13AE15B9F0C1F65E8DC6"
                                             "F3830CD62D3EE40A64736F8EBC188340F9DE0C3AFD37C4A9323182789F0F36E8"
                                             "22BA08957DCCA9FA0194CF6390DA01B6E419168099C80935B62B608A97DF9373"
                                             "C3B0B409FE32B6C4434159CB277ACE5EA8498B7366EC33A2A8615D7297CA85F5"
                                             "77359DCEB2E856C394DCA3975F95929479D2F052EDEDA211BBA664BE0E6503B7";
static const char* acmSignaturePssSha256 = "7C5E7652E5F31B6086514106DD23A4DA83DF4FA1FB206C758DF3C19416B355E1"
                                           "767780A05855DF871E0C189546615F45BFAC1A827033ED1C0518A8B1EDAE45D3"
                                           "A4320F81224795BA5F56EFF5FE9FB2E7A70D494355422C1FAB40CCA2576456A2"
                                           "5DD38F6A12F43981E6ED110BF74864D673831EB97AAD6C119A61C0B349DF2CAE"
                                           "54CD65EEAD88EA1FCD5E31D11634A3BACD5D332AE63F1D611BFAAF7D5F3B4D35"
                                           "9CFA5790317B2BFEF898F59ADE381C133D4ACA1C5637A55B4FF457EA6EAF3985"
                                           "12181B7C531B9881B7CBB4676DED4799B5A598A1605031B9B5C2D606BE01B2C9"
                                           "F1EB4FBF80FAFA57F525AA944FA1D1F26BDB5F9E7575880C5CFF966BBB52A4F8";
static const char* acmSignaturePssSha384 = "A8A8329A1A0F7B6455E4140A3C5EEE99B6D9E2FC209ABFA9EA3154D7C43BBD75"
                                           "2452C06F9A8E92A3ABF648CDAC322A5C7ABD0DA7126B6C56C3DB5DB0B47EC6EB"
                                           "2D1842B2A978D32D3FBCD52C2AB5814A39467F4B898C071E371F04D4E33DDB21"
                                           "510D9C1D95B9AEEF1CA39CAFBE93E73D287B756507E7D14C245FAB34227DC0B0"
                                           "125DD38E729AB17EA9B1ACCA1E384801FD4C2087E51A32B01D655AE527CA115B"
                                           "C9F6DE5F997261C04A6B6DF775EBB2DAAFB8AF643A41B15797701B9E05C914D7"
                                           "8D62418B76D140724CBF7F35C5BC215D403562F1DC8F1C4DB7093B953467472B"
                                           "C002632B6B7715F54612287F238768810C909DF15F1FD898477698553CC55B3F";

// The XMSS keys and signatures of the modules of signedAcm of versions 4.0 and 5.4, as Intel stores them, made for
// these tests with a signer written from RFC 8391: of the signed data themselves, and of their SHA-384
static const char* acmXmss40 =
    "E1AB09F38A17DF0B8D192B4670C6ACA11D38B8EA5CF7C4D6BD5EAA2BD92BCE24536C4302E18B5F65B1A33A6E8018866FA363"
    "9CF0C6DE59A5B8FD4880CE3719385F00000012D66426DDC6B803C73AFF227A1E9E58FD10831908AEDC88B09023FD464CFB04"
    "BC4D95BB8F709B8BD8B2A35D2A7DE11ABA12004AA4AFF64C08373C0894957CC23B82988BF265A46F6096BF18BE6C54A9B2BB"
    "9550B226113CE9F98CA641F11A003C4ABE440CD03F7E736D931842C41708342C877E318902792AC291B8B470DA626322391E"
    "B6F3609984764CE608C27AB801A42244E2940CB153FE7B9E008B9357409E2E94F9CDEE9A5A50BDD1A00B72925FB0C594503F"
    "D01C77D92EE900321C28EA8B224F7DA895E7BB5F719A02591C4AA20FE19747039B55F03A01E634AE60EA63A62FD410D54E4C"
    "32F9F18BBC118751F7A13078469E48060D5BD4ECDCC20E4A0D491994A32D436B3F93FB8F6AB0300B662C692544E7236D33DE"
    "CFB21E9338F43A77DD7E9E2A9C15E07CAF7ABF48BEE034CE64FAE58C30D970242B256825F9A258C1438709C33EF5EC6E44E5"
    "ADA55B2441E9E8C69E1FEE9E35DF05E4D37E81AAF17A50C30928E7C08EC1E25FC73DBC5642C812A6F917E232E72A8FD998F6"
    "3A42F27346EC4A34E041133453769084D7E91A73E7E0963AD0D7A339D3E42CA9833E2E2754705042591784517B4A12285832"
    "4902E99D18B303C2CF59AAFB70DE03D730F6EE760E820DA22D50B087A03727C9C629DA295A666D55FFBFBC43DF53EFD1048C"
    "3E70208B019F7AD75899737ECF3314B1CC89C371DBE2E4C30AF4EF9E86D4A0BECD17B66C9F0A4C8CDFE9870D6EF65533BA9F"
    "408FEE90D18ABD12FFA97FDCD17DBFD5847649490F60570977534BD469B1FF485DDFA85496878282B1655ECF83AC10CE13DD"
    "5025ACB5AA7D5D5235369B857135014895384F02147478D1646445DB513C8B97C870CC9D2C0356AEA4727F12B0E67885E8C3"
    "754FC00E5005647404D51023F65AB297EE2F96995164D1C2F6678D80B19ECCE1C119E5297525CBC98A51E0689FC3B4FDC688"
    "679F6E77B25C012FD94D5E5144268E9E132B6E5AFA2F2DEF6705EB7E55679CF94861F5F4CFAC3EBA3036DD49CD57A5A6EF3D"
    "18B065076AFF333D2D128186AAF895FFBEA4A2AC8279ACA74A8ED6FAB6CAE05A93A2C824F151AC58F67C859E93F7EAC3FCD8"
    "6D98BA3D0E35C72578624020B886CE6795E70D5311B100EB6378DD221463ACA628E6692FB66EA7A9F2C156B78A3FA95EBEAE"
    "8FDE91F72449C2CBEFE20F2019B0E3A03A07163AC42EFA8DEEDD01F63AAD675403AD933C5CE7B5476336E0EF71420E146F1B"
    "CD3422CD7F4B218687E3835672CD15F4F984F8DE5D337AD0A566425A2982DDF5B51EF3DBD4549CE31BAA3594E4BB41C7CF6C"
    "39B5C06EF300A92B82963DA6A3C7E53BC69A7C1FF93442B2BB539719A5F642C0E214510D19F21488E4A9D84ACFB11711D1F0"
    "387227983DA32AC926C86FCC60FBA9D0735321F8957A6F595F09B9A2894619FE74120C70770A2A40BDBD43AD1ED1EF0A49E7"
    "17D225B44F8E171E4DEDB975C352C2465F1B593963BFFC312E4E27C3C4AC93C20D1E7C71F5707DF8089391FF402FB46B3639"
    "C06CEE8CEFECC277ADC1D715647DB23C45D7B5CAC681D75BEC538A87012C73C621A7B867280AA43C0A0E6D508A4256AC2174"
    "D1D97A09D91929B960280A8F732E5F4C983552A90B4273C62FF98AC726BB2E81C4E6CC2CB0794695A532B1E5C5C04079960C"
    "C53C578CD75DEF3074E6C607DA3AC80254C204F5DB4CB2F3E21DAC82DBA92A204784CB93FF99DBAC189F4A35D19D2050F99B"
    "A5BE1D9713CA2591911C08B086B8FD4D93AC4AAACFC998F5619D95FF13C5FB99C821002A95D531D6B0811AA08BD8F6415C09"
    "4F5E9C778ED5D1115DB1795DF2FB760A1E492E0FD7FE40E780AF762F91DE2A951575308B0DC1DA8E7EEC5404F1440D73490C"
    "3085D5830402D3DC14F99A010067455D77EF849BB5CB52D6FAB8FFD5C73DF9B6A0FF6EDAB5C316CDC95B810B45F2498A9B71"
    "CA75DD94B47F0DDCC5F994D45E34F4BD311EFB41AA470C3574DCB32B6F4B66C81A86E89BA236519AE1F308BCD41ACCF8C865"
    "BEA0B7BC90FC41ED50CA5B4E46AFB340D906560F9D098DDE779508A1C185FC01CBF1029A3B07AE059705D6A1A91561BBEA5E"
    "BB4AC153436154BB201BF3CB118F6CBF480F65F80C7F10B1B6FC3853F2B9C73807A9059CDB310EF945A14009D33C81EA6DB8"
    "E58622C89EA4C967517712ACA98561B36053653855EAFF981A7C385D3259E954152859515174AF565910E0CA69C1B871C04E"
    "B4A8382383A20177C99DF5FE31EB9084C60976B4074292D7F5713961E6781F59B8A660140F64C09198480C9BE7373CEFBA88"
    "8D9C7728142E50DDCCEED704B7B7549B804FA199B10CF16322A1C01FB29A636FA4DFAA1392FA8DA26D3B9E86A95C614F49DA"
    "DC8D21ECA5934014755B5048C867FDFEF6E5B3C5E194005028AEDABBE2F6886945A957279C3065E1E2E9E392EA9A81A3F882"
    "E77B057A60A96AE3E05AA39CB8AF443A575EEA58147E80D47BB22602A03AD01FBEB203F16AD7EEE78E02A429181F62701DBC"
    "BB4C16A7A1AA4175DC10745DBBDED020A407BBB2A669FD5476A33C33506BAB20365814775E4106681BAB031C7DE3090040C5"
    "8FE547871185C1CE04352E8CA449672277487F8E46857394191A2A9E38BD0467E9126ED29E935629D5F73294D764586906A5"
    "23DFB87A64C1A33719A850936030CFE208E6D3B10BC18A1A72B01438442D6A13AA465718B3EF6250DB149AB3FBA3321ED07D"
    "E85CF0895359F0BEDEA95C15E5E04DFD41D5CE18CE6935BB2ABF84C8F8C277B26193E0C7487A1FCF57EE12287E8EFDE2C0BF"
    "312201C1D04CB91EDE9B9ECEDFA8B72998BA9589ACA20111BA1CDAE501BAF628292E528986B5D1531CE2988C8509A51F3840"
    "46B70A8EC164E3D7A0198D4FC19A77DBF44166C286BBFC58D3F27EFCD948D2EB0E0D144099061B491AAA05F7CF91B602CADF"
    "9C998DC8CFA1469471135381DF6B2CD9191CBE17C8A46A57CC50DACE9372727A7AA58373246F073A63389A5E011230927BC4"
    "E2810FA7A1F88FBB6A62DBC56EF7FC5BB7EAE5A162026455428A2558CBA564583EF42A4FE5C9E68C3D738A98129B8475BCC6"
    "EDD6CE77DF3F08C3AA4AEDBC6E3C8967391DF12F673A64379A24840EEA71DD63981C48054C4979406FC84FFB0B6FC1276E24"
    "C9DD4B1AC36F498EFDB5F60C9180CADD473487C74C300FB5511E31622EDF32FDBCA20F62E1515E5D2312CD7A24C1B3617797"
    "DA37E81F547A3CE6B28550FF3E2939A4D0F63CC47B12D7CF873DF5FF8B31198009C9BA5F9BE926394FEDE73753E33A9C6798"
    "45FA80BEFE1E0E6791415F7F8215834F4F11455F6A65756900C4B35A6E9E7C9ABC73A6895C8609565F21F155E405DDEDD830"
    "005C03F82B5CD01F296383461FC835E430C3403037760B93995BDE9DDA1E341A5C8E8B23D17ECB93F2F015CD45DF48A7FA8D"
    "5EBBD81EBFFF44B9A1AE286F7844D93218A3AF1D55457572251A88AF3FA4CBC1D297320C83C84B0C2CC7FE2DB3C4D104651B"
    "3F0B8D425A48D49A8B815F2C6B56D8BC014AD12542D9ECC43073A8C391F4675B25AB4159CC40D2994E95D001EBB4D5E38E0D"
    "E15FCAEB090F34E73AFC1AFE52CF919E805EE974F65229F899B5443136C96C605A91BDC097A6859AD58AE23F1939F26C1D0A"
    "7D438D8F68D38D1A1B898C97B5485F6D9D80B47790C85218450346A22EC8CA15F51CBD37BF8C2B077DD502B50E0B566BD477"
    "1294160E34779DB845C270443891D61B04DE40B081BD4F10958587C39BD3AC0C5C07D00E109CFE22A077D54967C89F29439F"
    "5BE2C8A5B7D3";
static const char* acmXmss54 =
    "A8B12472AB1A9179A7225BC11F54FFE2754135F16AB9AFB7FF449C2B5C272BBD536C4302E18B5F65B1A33A6E8018866FA363"
    "9CF0C6DE59A5B8FD4880CE3719382B1A0000E63759074A65241164437B01F3242651ABDB9CBDF97D46CAE6EA6ECFC9A392AC"
    "EBE21787920BE8A5EA773C4999C2F1DB2F0BF35B61906AAEBF91CFE2E18454BCA52EF79554955A69461BA0072DF01B1C9ECE"
    "F8B93DED2BFEABA674326D7EB9137888D5945B5BD6D0F8E98AB0DF77789B67B5DC633333CD86CEF30D7D7F2C68A23C4AA2E2"
    "633000F0E16C3424848F6FBCC38F7D770820849EF7562FFF3ED6FBFB21B73B952DCA92F2686055535C8296965924F588EF1C"
    "6884E86835FBDC45767713C7898C999A4EA364DACC6D34EEC17E7041A3A8911A5B289BC5A940F2B5D32954A501C45C68820A"
    "2591FA6CCABA4E38EB6EEF4136A65BC2DE9905E5EAB356DC207DD36D7B4F4EF52B31E62218055DA492B59ED1D0F425879BD9"
    "CA0A1AB0FC652BF4E1555283E8EB904A5BF959F337BDA712381CF1CAF6D20DE471C320EBA1C90D322BE953D8828E5625EA1A"
    "421D0027FBDE6FB54C8780803C5D40F5689BC10EFA033F4828A465E0C2D10488FF4B5886C0AEFFC9A9ABFB92592ABEA056D6"
    "56501BA5251A8FEEA1CAA1FC2124C9A37D2889189B47F5134EF2042536DC648BACB83A2CF1101F7FAAD8397F6CB4A56B7AAC"
    "7A37F24CA9C0CFD707FCE1F08F03EE45DC8C760DDD34CA2324F149ED93CB3CCE633C5EC0E4A439A4210BD9140F895B3005AB"
    "9CD809E9ACC4F1A100898DB9325D86A5FCD4D5243F1B60395BC62BDE712F5DA71A01A8DA0492DA78FA9CDB3ECA787BDC9F97"
    "0087285FE0566C9F26CF72785F50334A2198E3A205FFDBD701177CE8BAD78D114F4B1880A978D997073321F93B0D8598F804"
    "3C3845592775C2593E7375AD5D510FD7AD47FBF4B352EB457424DE46C0433BFBD389509284DD98028F439F944AD24C177E50"
    "2859E9271B7765FA1CE47D57FE9B596A681F56A9365F2A5134A435EC7138B6C58A026CE3F658CDB9978DC4611D2A0AA1FAA4"
    "60D36E2CB4167CFAA0B376F667378138A7EF92A57A734B1A4ADC9531DF38A755059BF9A1ACB8EC274F7E8F2FD19C58A30258"
    "1A44A1ABA340E2D67B26B3001E7A731AD4F99BD063C52EAED79A2CA04F4EE1A4A681B91E2F91FF1614D817186D584C586C3C"
    "E12A566C32B05B3ED1C0ED1DAE5E1BF15B8DF20634745FC4BA3FF141BC1C61E23910D58797FB551B33149C1EA29633F17804"
    "3599A6CEC39C0FD747220AEDC8EBD13649CB8A66070C58CAE190EDD7206C322542623F2CC7CFD2BF4FCC35A3225D570B42BC"
    "B3172442A3A1252077BD83E6271725650F23728ABA6DCE17129A5CAF411FC2D791F129B89C1ABA6654F59AFD03432DF9C9E0"
    "2202AF581EE037593B986585AC60C1E2FCED88D146178B991257098E1115D5642A56809AE4E4AFB3ACA9D7086BED858DD968"
    "0F5CBDC5912EF3CF0EB4A1D8DE8C7743094A81E5FF0CD53A16293A458251B533FA244B86EC9431C6313B61D5340494B76679"
    "27088D979DF4FC6A695E0F95F7148B71D87DB590703725A4BDEEB47F71F3D814FCEF3B687ABD8DDCF35C52612F5A3C497F4A"
    "9D41ACB8EF9F409A1D2C744487B60E9B00B8D655037753514CB3B759DAF8D1D32EC2F6347ED42C67B208EFAC864DB88BEA85"
    "81F01B5489B6B909114010AABEEAC09913CD83BDFFB7E4A4CED4B0559865DF2480EF5C3C6D3D17ED000D0A04C19376D38905"
    "DDF505DA1BC04322907ADADECA89B3C12E0B4E99D5ED1456202E473886E8FA5551154979FF5F8F3042B0C65BB23F6D42771B"
    "A6FF67DDE755E2E5532ED5872AC57D4AB85D254D9787DC32D36AFA4C8B4B99D1E25FBF5AC203A84D3F551B519DF6880AF0B3"
    "2B765EEA1FD4B5A56CCDF1BCB58ADA6D10E047811A041DA003C1C652C3B160BDC2A63491BD8A0749DB8D094376CA885AA002"
    "6EC655BB2EC6B1FA023497E3427A093C88B05100FFE15BCF5BBE982D772AF273EF1E3B8FB2F03515827B3E557F76D8FCE6B7"
    "4FE83749D248F7C3B9AEC4BEC400A058A06DF09BD80F8C931CA7BC2605218A1B54D4B93EF04C1C59FCD5178EA559ED074548"
    "FA6C2BCD5C6597AB48EEDF3C31B417EBF435060879CC7F57AA7435EA570FCB87C449E93902651217DA1A7A58FF90CD165D69"
    "EF84072BEF740ED27A14ACB9907735CC3AFFC1DABA667727AD5E1B4B2E4592AF154A55D8FED5B71464848DDB71EDC9845C3C"
    "E26FF5B6EE09A737FB573E1FAA186D137BDA177D0D33644DF7A407EAE3741E9CD1E0B24077732635FB5F0B66B7B5CBE42F1B"
    "F69094402C0385FE6D1D302623054DAB69D783BBA996037F0ABDD9554AFE1663B978F17D49D7CB395C6FC4390E1E6BB1E81F"
    "3996438B38EEEA2A4A1C4D55BCB112A787BCBDF9B39164DA0A59AF5F723B778DEA02B11208BA611466D014F371BCF7D36BF2"
    "6601460BCB323453221CE871B051BA5CAE7CA0B599EA582501A770A085823937290FD54A7930278B36B8C0CDBF43992E2609"
    "C44E2F36701A631F61747B1847139C568B39C3D644EBDBC7F3BD67B026F7846546652E6B2F5E03C913CC72C2395281411620"
    "629926137F21B13C676E127C6E5DB5ECD758D3FE09DEB4CD4C296E892DD5F80B05DD065F8CFBB32701F41A5D2CF1B702031A"
    "4114A261E2D8DB96EECF428021F680AD8B3B107D959A08586FD003720B05A5179B3A2CC26845296FEB9296A4136A40DBF5F5"
    "6C1B1E09F4D7743E6EA6B6C22FA9013F65C08E000D097E4D81AE582F301716536672F20564C3E83D485C9B1C381C2F506214"
    "25B316D3F0B72A749C8299B7F835A43E9CC1EBF8073316EE1352C4AC465DE24A86FBBD6E73F1EA250FBC9C2553DEC07D9F68"
    "66EDE7D26826B114E5802192FBA459F6007721931673AD7086DE76A13F5725CEFEAEB84177836909A996369FC182AC43669D"
    "9B1B8650D9E2E3D2B67A244EF9B38C76DF9662B44D3AFEDD5805F82887608E8502216D03CA79AE7107C58490F382AE4ABE4C"
    "D61FDBF7EF35A1CBE72CC17A39C5C0D879A6484B486A991A0493ED859817788834F4D15F9C3B87C2CDD20DF2EB2BD9E33EFF"
    "7C25ED4EBE98D719481A64DA4B363AFE3769BE0D1FE9DA80B8DDD0D2D4E3954C5868CBD9E0D13405152F3E5D129B8475BCC6"
    "EDD6CE77DF3F08C3AA4AEDBC6E3C8967391DF12F673A64379A24840EEA71DD63981C48054C4979406FC84FFB0B6FC1276E24"
    "C9DD4B1AC36F498EFDB5F60C9180CADD473487C74C300FB5511E31622EDF32FDBCA20F62E1515E5D2312CD7A24C1B3617797"
    "DA37E81F547A3CE6B28550FF3E2939A4D0F63CC47B12D7CF873DF5FF8B31198009C9BA5F9BE926394FEDE73753E33A9C6798"
    "45FA80BEFE1E0E6791415F7F8215834F4F11455F6A65756900C4B35A6E9E7C9ABC73A6895C8609565F21F155E405DDEDD830"
    "005C03F82B5CD01F296383461FC835E430C3403037760B93995BDE9DDA1E341A5C8E8B23D17ECB93F2F015CD45DF48A7FA8D"
    "5EBBD81EBFFF44B9A1AE286F7844D93218A3AF1D55457572251A88AF3FA4CBC1D297320C83C84B0C2CC7FE2DB3C4D104651B"
    "3F0B8D425A48D49A8B815F2C6B56D8BC014AD12542D9ECC43073A8C391F4675B25AB4159CC40D2994E95D001EBB4D5E38E0D"
    "E15FCAEB090F34E73AFC1AFE52CF919E805EE974F65229F899B5443136C96C605A91BDC097A6859AD58AE23F1939F26C1D0A"
    "7D438D8F68D38D1A1B898C97B5485F6D9D80B47790C85218450346A22EC8CA15F51CBD37BF8C2B077DD502B50E0B566BD477"
    "1294160E34779DB845C270443891D61B04DE40B081BD4F10958587C39BD3AC0C5C07D00E109CFE22A077D54967C89F29439F"
    "5BE2C8A5B7D3";

// A signed startup ACM with 40h bytes of scratch space and 80h bytes of code, and the XMSS key and signature given
// in the room of B00h bytes that versions 4.0 and 5.4 have for them
static std::string signedAcm(const UINT32 version, const char* signature, const char* xmss = NULL)
{
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string number = bytesOfHex(signature);
    const bool hasExponent = version == INTEL_ACM_HEADER_VERSION_0_0;
    const bool hasXmss = version == INTEL_ACM_HEADER_VERSION_4_0 || version == INTEL_ACM_HEADER_VERSION_5_4;
    std::string header(sizeof(INTEL_ACM_HEADER), '\0');
    header += std::string(modulus.rbegin(), modulus.rend());
    if (hasExponent)
        header += std::string("\x11\0\0\0", 4);
    header += std::string(number.rbegin(), number.rend());
    std::string xmssRoom;
    if (xmss)
        xmssRoom = bytesOfHex(xmss);
    xmssRoom.resize(0xB00, '\0');
    if (hasXmss)
        header += xmssRoom;
    const std::string acm = header + std::string(0x40, '\xA5') + std::string(0x80, '\x3C');
    std::string result = acm;
    put(result, offsetof(INTEL_ACM_HEADER, ModuleType), INTEL_ACM_MODULE_TYPE, 2);
    put(result, offsetof(INTEL_ACM_HEADER, ModuleSubtype), INTEL_ACM_SUBTYPE_STARTUP, 2);
    put(result, offsetof(INTEL_ACM_HEADER, HeaderSize), header.size() / 4, 4);
    put(result, offsetof(INTEL_ACM_HEADER, HeaderVersion), version, 4);
    put(result, offsetof(INTEL_ACM_HEADER, ModuleVendor), INTEL_ACM_VENDOR, 4);
    put(result, offsetof(INTEL_ACM_HEADER, ModuleSize), acm.size() / 4, 4);
    put(result, offsetof(INTEL_ACM_HEADER, KeySize), modulus.size() / 4, 4);
    put(result, offsetof(INTEL_ACM_HEADER, ScratchSpaceSize), 0x40 / 4, 4);
    return result;
}

// A volume ending at 4 GB: a raw file with the bytes given at 60h, and a FIT listing a startup ACM there
static UByteArray startupAcmImage(const std::string & acm)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, acm));
    const size_t fitOffset = 0x48 + ((0x18 + acm.size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("An ACM in a raw area is an item, whether or not a FIT lists it")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const struct {
        UINT16 moduleSubtype;
        UINT8 subtype;
        const char* name;
    } cases[] = { { INTEL_ACM_SUBTYPE_TXT, Subtypes::TxtAcm, "TXT ACM" },
                  { INTEL_ACM_SUBTYPE_STARTUP, Subtypes::StartupAcm, "Startup ACM" },
                  { INTEL_ACM_SUBTYPE_BOOT_GUARD, Subtypes::BootGuardAcm, "Boot Guard ACM" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
        put(acm, 2, cases[i].moduleSubtype, 2);
        put(acm, offsetof(INTEL_ACM_HEADER, DateYear), 0x2021, 2);
        put(acm, offsetof(INTEL_ACM_HEADER, DateMonth), 0x04, 1);
        put(acm, offsetof(INTEL_ACM_HEADER, DateDay), 0x27, 1);
        const UByteArray image = componentImage(acm);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::IntelAcm) == 1);
        const UModelIndex item = firstItem(model, Types::IntelAcm);
        CHECK(model.subtype(item) == cases[i].subtype);
        CHECK(str(model.name(item)) == cases[i].name);
        CHECK(model.base(item) == 0x68);
        CHECK(model.headerSize(item) == 4 * ACM_V3_HEADER_DWORDS);
        CHECK(model.fullSize(item) == acm.size());
        CHECK(str(model.info(item)).find("\nHeader version: 00030000h\n") != std::string::npos);
        CHECK(str(model.info(item)).find("\nDate: 2021-04-27\n") != std::string::npos);
        // Keys, signatures and lists are for the Security tab, which tells only of a module the FIT lists
        CHECK(str(model.info(item)).find("public key") == std::string::npos);
        CHECK(parser.getSecurityInfo().isEmpty());
        CHECK(parser.getPublicKeys().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The signatures of an ACM are verified the way its header version has them")
{
    const struct {
        UINT32 version;
        const char* signature;
        const char* xmss;
        UINT16 algorithm;
        const char* lines;
    } cases[] = {
        { INTEL_ACM_HEADER_VERSION_0_0, acmSignatureBareSha256, NULL, TCG_HASH_ALGORITHM_ID_SHA256,
          "\nRSA signature: valid" },
        { INTEL_ACM_HEADER_VERSION_0_0, acmSignatureBareSha1, NULL, TCG_HASH_ALGORITHM_ID_SHA1,
          "\nRSA signature: valid" },
        { INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256, NULL, TCG_HASH_ALGORITHM_ID_SHA256,
          "\nRSA signature: valid" },
        { INTEL_ACM_HEADER_VERSION_4_0, acmSignaturePssSha256, acmXmss40, TCG_HASH_ALGORITHM_ID_SHA256,
          "\nRSA signature: valid\nXMSS signature: valid" },
        { INTEL_ACM_HEADER_VERSION_5_4, acmSignaturePssSha384, acmXmss54, TCG_HASH_ALGORITHM_ID_SHA384,
          "\nRSA signature: valid\nXMSS signature: valid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string acm = signedAcm(cases[i].version, cases[i].signature, cases[i].xmss);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(acm)) == U_SUCCESS);
        REQUIRE(countItems(model, Types::IntelAcm) == 1);
        const UModelIndex item = firstItem(model, Types::IntelAcm);
        const std::string info = str(model.info(item));
        const std::string lines = cases[i].lines;
        REQUIRE(info.size() > lines.size());
        CHECK(info.substr(info.size() - lines.size()) == lines);
        CHECK_FALSE(hasMessage(parser, "ACM"));

        // The start of the header and the code behind the scratch space, as two parts of one record, and once more
        // for the XMSS signature
        const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, item);
        const size_t expectedParts = cases[i].xmss ? 4 : 2;
        REQUIRE(parts.size() == expectedParts);
        const UINT32 codeSize = 0x80;
        const UINT32 expected[2][2] = {
            { model.base(item), (UINT32)sizeof(INTEL_ACM_HEADER) },
            { model.base(item) + (UINT32)acm.size() - codeSize, codeSize },
        };
        for (size_t j = 0; j < parts.size(); j++) {
            CAPTURE(j);
            CHECK(parts[j].offset == expected[j % 2][0]);
            CHECK(parts[j].size == expected[j % 2][1]);
            CHECK(parts[j].group == parts[j - j % 2].group);
            CHECK(parts[j].algorithm == cases[i].algorithm);
            CHECK(parts[j].result == IntegrityResults::Valid);
        }
        CHECK(parts[0].mechanism == IntegrityMechanisms::AcmSignature);
        const UINT32 headerSize = (UINT32)sizeof(INTEL_ACM_HEADER);
        CHECK(isCoveredBySignature(model, item, headerSize, (UINT32)acm.size() - codeSize - headerSize,
                                   IntegrityResults::Valid));
        if (expectedParts == 4) {
            CHECK(parts[2].mechanism == IntegrityMechanisms::AcmXmss);
            CHECK(parts[2].group != parts[0].group);
        }
    }
}

TEST_CASE("A change to what the signature of an ACM covers is an error, one to its scratch space isn't")
{
    const struct {
        size_t offset; // From the start of the module, or from its end if negative
        bool fromEnd;
        bool valid;
        bool xmssValid; // The XMSS signature covers the same data, but not the RSA key
    } cases[] = {
        { offsetof(INTEL_ACM_HEADER, Reserved), false, false, false },
        { sizeof(INTEL_ACM_HEADER) + 5, false, false, true }, // The key
        { 0x80 + 0x40, true, true, true },                    // The first byte of the scratch space
        { 0x80 + 1, true, true, true },                       // And its last one
        { 0x80, true, false, false },                         // The first byte of the code
        { 1, true, false, false },
    };
    const struct {
        UINT32 version;
        const char* signature;
        const char* xmss;
    } kinds[] = {
        { INTEL_ACM_HEADER_VERSION_0_0, acmSignatureBareSha256, NULL },
        { INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256, NULL },
        { INTEL_ACM_HEADER_VERSION_5_4, acmSignaturePssSha384, acmXmss54 },
    };
    for (size_t kind = 0; kind < sizeof(kinds) / sizeof(kinds[0]); kind++) {
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            CAPTURE(kind);
            CAPTURE(i);
            std::string acm = signedAcm(kinds[kind].version, kinds[kind].signature, kinds[kind].xmss);
            const size_t changed = cases[i].fromEnd ? acm.size() - cases[i].offset : cases[i].offset;
            acm[changed] = (char)(acm[changed] ^ 1);
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(componentImage(acm)) == U_SUCCESS);
            const UModelIndex item = firstItem(model, Types::IntelAcm);
            REQUIRE(item.isValid());
            const char* const result = cases[i].valid ? "\nRSA signature: valid" : "\nRSA signature: invalid";
            CHECK(str(model.info(item)).find(result) != std::string::npos);
            const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, item);
            const size_t expectedParts = kinds[kind].xmss ? 4 : 2;
            REQUIRE(parts.size() == expectedParts);
            const UINT8 expected = cases[i].valid ? IntegrityResults::Valid : IntegrityResults::Invalid;
            CHECK(parts[0].result == expected);
            CHECK(parts[1].result == expected);
            const int position = messagePosition(parser, AcmMessages::SignatureInvalid);
            CHECK((position < 0) == cases[i].valid);
            if (position >= 0) {
                CHECK((parser.getMessages()[position].index == item));
                CHECK(messageLevel(parser, "RSA signature of the Intel ACM is invalid") == MessageLevels::Error);
            }
            if (!kinds[kind].xmss)
                continue;
            const char* const xmssResult =
                cases[i].xmssValid ? "\nXMSS signature: valid" : "\nXMSS signature: invalid";
            CHECK(str(model.info(item)).find(xmssResult) != std::string::npos);
            const UINT8 xmssExpected = cases[i].xmssValid ? IntegrityResults::Valid : IntegrityResults::Invalid;
            CHECK(parts[2].result == xmssExpected);
            CHECK(parts[3].result == xmssExpected);
            CHECK((messagePosition(parser, AcmMessages::XmssSignatureInvalid) < 0) == cases[i].xmssValid);
        }
    }
}

TEST_CASE("The signature of each ACM has records of its own, and one in compressed data has none")
{
    const std::string acm = signedAcm(INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256);
    const std::string gap(8, '\x3C');
    const std::string raw = gap + acm + gap + acm + gap;
    const std::string file = ffsFile(0x47, EFI_FV_FILETYPE_RAW, raw);
    const std::string section = ffsSection(EFI_SECTION_RAW, raw);
    const UByteArray packed = tianoCompress(toBytes(section), COMPRESSION_ALGORITHM_EFI11);
    std::vector<std::string> files(1, file);
    files.push_back(ffsFile(0x48, EFI_FV_FILETYPE_FREEFORM, compressedSection(packed, (UINT32)section.size())));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files))) == U_SUCCESS);

    std::vector<UModelIndex> items;
    const UModelIndex rawFile = model.index(0, 0, firstItem(model, Types::Volume));
    const UModelIndex rawSection = model.index(0, 0, firstItem(model, Types::Section));
    const UModelIndex parents[] = { rawFile, rawSection };
    for (size_t i = 0; i < 2; i++) {
        REQUIRE(countItems(model, Types::IntelAcm, parents[i]) == 2);
        items.push_back(model.index(1, 0, parents[i]));
        items.push_back(model.index(3, 0, parents[i]));
    }
    for (size_t i = 0; i < items.size(); i++) {
        CAPTURE(i);
        CHECK(str(model.info(items[i])).find("\nRSA signature: valid") != std::string::npos);
    }
    REQUIRE(integrityOf(model, items[0]).size() == 2);
    REQUIRE(integrityOf(model, items[1]).size() == 2);
    CHECK(integrityOf(model, items[0])[0].group != integrityOf(model, items[1])[0].group);
    CHECK(integrityOf(model, items[2]).empty());
    CHECK(integrityOf(model, items[3]).empty());
    CHECK(model.records(items[2], RecordKinds::SignatureBlock).empty());
    CHECK_FALSE(hasMessage(parser, "decompressed data"));
}

TEST_CASE("An image of nothing but ACMs has only the signatures of the first ones verified")
{
    const std::string acm = signedAcm(INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256);
    std::string raw(8, '\x3C');
    for (int i = 0; i < MAX_VERIFIED_ACMS + 1; i++)
        raw += acm;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(componentImage(raw)) == U_SUCCESS);
    const UModelIndex last = model.index(MAX_VERIFIED_ACMS + 1, 0, firstItem(model, Types::IntelAcm).parent());
    REQUIRE(model.type(last) == Types::IntelAcm);
    const UModelIndex before = model.index(MAX_VERIFIED_ACMS, 0, last.parent());
    CHECK(str(model.info(before)).find("\nRSA signature: valid") != std::string::npos);
    CHECK(str(model.info(last)).find("\nRSA signature: not verified, the image has too many ACMs")
          != std::string::npos);
    REQUIRE(integrityOf(model, last).size() == 2);
    CHECK(integrityOf(model, last)[0].result == IntegrityResults::NotVerified);
}

TEST_CASE("The FIT repeats the result of an ACM's signature, and reports it only for one that is no item")
{
    std::string acm = signedAcm(INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256);
    std::string changed = acm;
    changed[changed.size() - 1] = 'x';
    const size_t code = 0x80;
    const struct {
        std::string acm;
        const char* result;
        size_t errors;
        bool isItem;
    } cases[] = {
        { acm, "valid", 0, true },
        { changed, "invalid", 1, true },
        // Its code goes on behind the file it starts in, where the next file is
        { acm.substr(0, acm.size() - code), "invalid", 1, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(cases[i].acm)) == U_SUCCESS);
        CHECK(firstItem(model, Types::IntelAcm).isValid() == cases[i].isItem);
        const std::string line = std::string("RSA signature: ") + cases[i].result + "\n";
        CHECK(str(parser.getSecurityInfo()).find("\nACM " + line) != std::string::npos);
        CHECK(fitEntryInfo(model, 1).find("\n" + line) != std::string::npos);
        CHECK(messageCount(parser, "RSA signature of the Intel ACM is invalid") == cases[i].errors);
    }
}

TEST_CASE("The signature of an ACM with a key of another size or an unknown version isn't verified")
{
    std::string acm = signedAcm(INTEL_ACM_HEADER_VERSION_3_0, acmSignaturePkcs1Sha256);
    put(acm, offsetof(INTEL_ACM_HEADER, HeaderVersion), 0x90000, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
    CHECK(
        str(parser.getSecurityInfo()).find("\nACM RSA signature: not verified\n  the header version is unknown\n")
        != std::string::npos);
    CHECK(messageCount(parser, "RSA signature of the Intel ACM is invalid") == 0);
}

TEST_CASE("An ACM behind the files of a volume is an item of the volume")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
    std::string volume =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, "Test")), 0x1000);
    volume.replace(0x800, acm.size(), acm);
    const UByteArray image = toBytes(volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::IntelAcm) == 1);
    const UModelIndex item = firstItem(model, Types::IntelAcm);
    CHECK(model.base(item) == 0x800);
    CHECK(model.type(item.parent()) == Types::Volume);
    CHECK_FALSE(unknownVolumeData(parser));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Bytes that only start like an ACM make no item")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const struct {
        size_t offset;
        UINT32 value;
    } fields[] = {
        { 0x00, 0x00020002 },                    // An unknown subtype
        { 0x08, 0x20000 },                       // An unknown header version
        { 0x10, 0x8087 },                        // Another vendor
        { 0x04, 0x20 },                          // A header too small for its key
        { 0x78, 0 },                             // No key
        { 0x7C, 0x41 },                          // Scratch space past the end of the module
        { INTEL_ACM_MODULE_SIZE_OFFSET, 0x200 }, // A module past the end of the area
        { INTEL_ACM_MODULE_SIZE_OFFSET, 0x40000000 + ACM_V3_HEADER_DWORDS + 0x40 }, // Right in 32 bits only
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        CAPTURE(i);
        std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
        put(acm, fields[i].offset, fields[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(acm)) == U_SUCCESS);
        CHECK(countItems(model, Types::IntelAcm) == 0);
        CHECK_FALSE(hasMessage(parser, "ACM"));
    }
}

TEST_CASE("An ACM can have a key of up to 400h bytes")
{
    for (UINT32 i = 0; i < 2; i++) {
        CAPTURE(i);
        const UINT32 keyDwords = 0x100 + i;
        const UINT32 headerDwords = sizeof(INTEL_ACM_HEADER) / 4 + 2 * keyDwords;
        std::string acm = acmV3(headerDwords + 0x40, 4 * (headerDwords + 0x40));
        put(acm, offsetof(INTEL_ACM_HEADER, HeaderSize), headerDwords, 4);
        put(acm, offsetof(INTEL_ACM_HEADER, KeySize), keyDwords, 4);
        const UByteArray bytes = toBytes(acm);
        IntelAcm read;
        CHECK(readIntelAcm(ByteReader(bytes), 0, read) == (i == 0));
    }
}

TEST_CASE("A FIT entry shows a startup ACM's size in bytes")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const UByteArray image = startupAcmImage(acmV3(moduleDwords, 4 * moduleDwords));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::string info = fitEntryInfo(model, 1);
    CHECK(info.find("\nEntry point: ") != std::string::npos);
    CHECK(info.find(str(usprintf("\nComponent size: %Xh (%u)\n", 4 * moduleDwords, 4 * moduleDwords)))
          != std::string::npos);
}

TEST_CASE("A startup ACM whose sizes contradict each other is an error")
{
    // The size of the module counts dwords, and the first one here is right only when its size in bytes is cut to
    // 32 bits. The others leave no room for the key
    const struct {
        size_t offset;
        UINT32 value;
    } fields[] = { { INTEL_ACM_MODULE_SIZE_OFFSET, 0x40000000 + ACM_V3_HEADER_DWORDS + 0x40 },
                   { 0x04, 0x20 },
                   { 0x78, 0x61 } };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        CAPTURE(i);
        std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * (ACM_V3_HEADER_DWORDS + 0x40));
        put(acm, fields[i].offset, fields[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        CHECK(messageLevel(parser, "Unable to parse ACM") == MessageLevels::Error);
        CHECK(fitEntryInfo(model, 1).find("\nSize: 1h (1)\n") != std::string::npos);
        CHECK(fitEntryInfo(model, 1).find("Entry point") == std::string::npos);
        CHECK(fitEntryInfo(model, 1).find("Component size") == std::string::npos);
        CHECK(parser.getPublicKeys().empty());
    }
}

TEST_CASE("A FIT startup ACM that runs past the file it starts in is read from the volume")
{
    // The raw file holds only the ACM's header, while the module is 100h bytes longer
    const UByteArray image = startupAcmImage(acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * ACM_V3_HEADER_DWORDS));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "Unable to parse ACM"));
    CHECK(fitEntryInfo(model, 1).find("\nEntry point: ") != std::string::npos);
    CHECK(model.type(fitTarget(model, 1)) != Types::Volume);
}

TEST_CASE("A startup ACM of an unknown version and subtype is shown with a warning about each")
{
    std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * (ACM_V3_HEADER_DWORDS + 0x40));
    put(acm, 0x02, 7, 2);
    put(acm, 0x08, 0x90000, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
    CHECK(messageLevel(parser, "Intel ACM with unknown header version 00090000h found") == MessageLevels::Warning);
    CHECK(messageLevel(parser, "Intel ACM with unknown subtype 0007h found") == MessageLevels::Warning);
    CHECK(str(parser.getSecurityInfo()).find("Unknown ACM (0007h) found at base 60h\n") != std::string::npos);
}

TEST_CASE("Only the header of version 0.0 states the exponent of its key")
{
    // Behind a key of 100h bytes, in front of the signature
    const UINT32 headerDwords = (0x80 + 2 * 0x100 + 4) / 4;
    std::string acm(4 * headerDwords, '\0');
    put(acm, 0, INTEL_ACM_MODULE_TYPE, 2);
    put(acm, 2, INTEL_ACM_SUBTYPE_STARTUP, 2);
    put(acm, 4, headerDwords, 4);
    put(acm, 0x10, INTEL_ACM_VENDOR, 4);
    put(acm, INTEL_ACM_MODULE_SIZE_OFFSET, headerDwords, 4);
    put(acm, 0x78, 0x40, 4);
    acm.replace(0x80, 0x100, std::string(0x100, '\x11'));
    put(acm, 0x180, INTEL_ACM_OLD_RSA_EXPONENT, 4);
    acm.replace(0x184, 0x100, std::string(0x100, '\x22'));
    const struct {
        UINT32 version;
        const char* exponent;
        const char* signatureStart;
    } cases[] = { { INTEL_ACM_HEADER_VERSION_0_0, "11h", "2222222222" },
                  { INTEL_ACM_HEADER_VERSION_3_0, "10001h", "1100000022" } };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        put(acm, 0x08, cases[i].version, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        const std::string info = str(parser.getSecurityInfo());
        CHECK(info.find(std::string("ACM RSA public key exponent: ") + cases[i].exponent + "\n")
              != std::string::npos);
        CHECK(info.find(std::string("ACM RSA signature:\n") + cases[i].signatureStart) != std::string::npos);
    }
}

// The security info of a volume whose FIT lists one startup ACM of header version 4.0, with a header of the given
// size in dwords: 3A0h holds the XMSS key and signature, whose index is 95
static std::string acmV4SecurityInfo(const UINT32 headerSize, FfsParser & parser)
{
    std::string acm(4 * headerSize, '\0');
    put(acm, 0, 2, 2);
    put(acm, 2, 1, 2);
    put(acm, 4, headerSize, 4);
    put(acm, 8, 0x40000, 4);
    put(acm, 0x10, 0x8086, 4);
    put(acm, 0x18, headerSize, 4);
    put(acm, 0x78, 0x60, 4);
    acm.replace(0x80, 0x300, std::string(0x300, '\x11'));
    if (acm.size() >= 0x3C4) {
        acm.replace(0x380, 0x20, std::string(0x20, '\x22'));
        acm.replace(0x3A0, 0x20, std::string(0x20, '\x33'));
        put(acm, 0x3C0, 95, 4);
    }
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, acm));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, fitOffset)))) == U_SUCCESS);
    return str(parser.getSecurityInfo());
}

TEST_CASE("A version 4.0 ACM header holds an XMSS public key and signature")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = acmV4SecurityInfo(0x3A0, parser);
    CHECK(info.find("ACM XMSS public key root:\n" + std::string(64, '2') + "\n") != std::string::npos);
    CHECK(info.find("ACM XMSS public key seed:\n" + std::string(64, '3') + "\n") != std::string::npos);
    CHECK(info.find("ACM XMSS signature index: 95\n") != std::string::npos);
    // The XMSS signature is verified only when the RSA signature is, which this key of filler bytes can't be
    CHECK(info.find("ACM RSA signature: not verified, it isn't supported\n") != std::string::npos);
    CHECK(info.find("ACM XMSS signature: not verified, it isn't supported\n") != std::string::npos);
    CHECK(commonResult(model, IntegrityMechanisms::AcmXmss) == IntegrityResults::NotVerified);
    CHECK_FALSE(hasMessage(parser, "unknown header version"));
}

TEST_CASE("A version 4.0 ACM header too small for the XMSS fields says so")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = acmV4SecurityInfo(0xE0, parser);
    CHECK(info.find("ACM XMSS") == std::string::npos);
    CHECK(hasMessage(parser, "Intel ACM header of version 00040000h is too small for its XMSS key and signature"));
}

// A startup ACM of version 3.0 with an information table of version 5: a chipset list at 80h of the code, a
// processor list at A0h and a TPM list at D0h
static std::string acmWithLists()
{
    const UINT32 code = 4 * ACM_V3_HEADER_DWORDS;
    std::string acm = acmV3(ACM_V3_HEADER_DWORDS + 0x40, code + 0x100);
    acm.replace(code, 16, INTEL_ACM_INFO_UUID.constData(), 16);
    acm[code + 0x11] = INTEL_ACM_INFO_VERSION_TPM;
    put(acm, code + 0x14, code + 0x80, 4);
    put(acm, code + 0x24, 0x00030112, 4); // Version 12h, revision 1.3.0
    put(acm, code + 0x28, code + 0xA0, 4);
    put(acm, code + 0x2C, code + 0xD0, 4);
    put(acm, code + 0x80, 1, 4);
    put(acm, code + 0x88, 0x8086, 2);
    put(acm, code + 0x8A, 0xB00C, 2);
    put(acm, code + 0xA0, 1, 4);
    put(acm, code + 0xA4, 0x906A0, 4);
    put(acm, code + 0xA8, 0xFFF3FF0, 4);
    put(acm, code + 0xD0, 2, 4);
    put(acm, code + 0xD4, 2, 2);
    put(acm, code + 0xD6, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(acm, code + 0xD8, TCG_HASH_ALGORITHM_ID_SHA384, 2);
    return acm;
}

TEST_CASE("The information table of an ACM lists what the module runs on")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(startupAcmImage(acmWithLists())) == U_SUCCESS);
    const std::string info = str(parser.getSecurityInfo());
    CHECK(info.find("\nACM information table:\nChipset ACM type: 00h\nVersion: 05h\n") != std::string::npos);
    CHECK(info.find("\nACM version: 12h\nACM revision: 1.3.0\n"
                    "Chipset IDs: 1\n"
                    "Flags: 00000000h, Vendor ID: 8086h, Device ID: B00Ch, Revision ID: 0000h\n"
                    "Processor IDs: 1\n"
                    "FMS: 000906A0h, FMS mask: 0FFF3FF0h, Platform ID: 0000000000000000h, "
                    "Platform mask: 0000000000000000h\n"
                    "TPM capabilities: 00000002h\n"
                    "TPM algorithms: SHA256 SHA384\n")
          != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "ACM information table"));
}

TEST_CASE("A list of an ACM that runs past the module is an error and leaves the other lists")
{
    // The bytes behind the module belong to the file, so the number of entries has to fit into the module itself.
    // The last count is a negative number in 32 bits
    const UINT32 counts[] = { 8, 0x10000000, 0xFFFFFFFF };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string acm = acmWithLists() + std::string(0x100, '\0');
        put(acm, 4 * ACM_V3_HEADER_DWORDS + 0x80, counts[i], 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        const std::string info = str(parser.getSecurityInfo());
        CHECK(info.find("Chipset IDs") == std::string::npos);
        CHECK(info.find("Processor IDs: 1\n") != std::string::npos);
        CHECK(info.find("TPM algorithms: SHA256 SHA384\n") != std::string::npos);
        CHECK(messageLevel(parser, "Unable to parse the lists of the ACM information table")
              == MessageLevels::Error);
    }
}

TEST_CASE("The information table has the lists of its version only")
{
    const struct {
        char version;
        bool processors;
        bool algorithms;
    } cases[] = { { 3, false, false }, { 4, true, false }, { 5, true, true } };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string acm = acmWithLists();
        acm[4 * ACM_V3_HEADER_DWORDS + 0x11] = cases[i].version;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(startupAcmImage(acm)) == U_SUCCESS);
        const std::string info = str(parser.getSecurityInfo());
        CHECK((info.find("Processor IDs") != std::string::npos) == cases[i].processors);
        CHECK((info.find("TPM algorithms") != std::string::npos) == cases[i].algorithms);
    }
}

TEST_SUITE_END();

}
