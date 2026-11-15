'use strict';

const { describe, it } = require('node:test');
const assert = require('node:assert/strict');
const dgram = require('node:dgram');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const { assertUnicastIpv4 } = require('../lib/address');
const { mangle, mix, decrypt, encrypt } = require('../lib/crypto');
const { discoveryDelayMs, MODULE_TYPES } = require('../lib/constants');
const { configObject, configTxt } = require('../lib/descriptors');

// Directory of the OM device-interfaces XML files (OM installation, configuration/com.grenton.om/device-interfaces);
// the tests that read them are skipped when OM_INTERFACES_DIR is unset or the file is absent.
const OM_INTERFACES = process.env.OM_INTERFACES_DIR || path.join(os.homedir(), 'OM', 'device-interfaces');
const { createDevice } = require('../lib/device');
const {
  buildDiscoveryRequest,
  buildSetKeyPlain,
  identifyFrame,
  parseSetKey,
  seal,
} = require('../lib/frames');
const { createJournal } = require('../lib/journal');
const { parseInterfaceFile } = require('../lib/omx');
const { probeExpressions, probePacket } = require('../lib/probe');
const { readProjectKeyFromBuffer } = require('../lib/project');
const { classifyProof } = require('../lib/proof');
const { createOm, runAcceptance } = require('../lib/scenario');
const { createTftpServer, getFile, putFile, rrqPacket } = require('../lib/tftp');
const { syntheticUserLua } = require('../lib/user-lua');
const { buildVectors, writeVectors } = require('../lib/vectors');
const { renderHeader } = require('../lib/xml-header');
const { writeZip, readEntry } = require('../lib/zip');

function factory() {
  return {
    key: Buffer.from('00112233445566778899aabbccddeeff', 'hex'),
    iv: Buffer.from('ffeeddccbbaa99887766554433221100', 'hex'),
    mix: Buffer.from('0f1e2d3c4b5a69788796a5b4c3d2e1f0', 'hex'),
  };
}

function fillingRandom() {
  let tick = 1;
  return (size) => {
    const buf = Buffer.alloc(size);
    for (let i = 0; i < size; i += 1) buf[i] = (tick + i) & 0xff;
    tick = (tick + 17) & 0xff;
    if (tick === 0) tick = 1;
    return buf;
  };
}

function pair(nowValue = 12345) {
  const keys = factory();
  const projectKey = Buffer.from('BBBBBBBBBBBBBBBB', 'ascii');
  const projectIv = Buffer.from('0102030405060708090a0b0c0d0e0f10', 'hex');
  const random = fillingRandom();
  let now = nowValue;
  const journal = createJournal();
  const device = createDevice({
    factory: keys,
    sn: 0x01020304,
    mac: Buffer.from('aabbccddeeff', 'hex'),
    secret: 'TestKey!',
    ip: '10.0.0.10',
    random,
    now: () => now,
    journal,
    fwVer: '9.9.9',
  });
  const om = createOm({
    factory: keys,
    projectKey,
    projectIv,
    secret: 'TestKey!',
    sn: 0x01020304,
    deviceIp: '10.1.0.20',
    gateway: '10.1.0.1',
    peer: { address: '10.0.0.2', port: 41000 },
    random,
  });
  return { device, om, projectKey, journal, setNow(value) { now = value; } };
}

describe('kryptografia', () => {
  it('mix składa klucz z ośmiu znaków bez rozszerzania hasła', () => {
    const out = mix(Buffer.alloc(16, 0x11), Buffer.from('ABCDEFGH', 'ascii'));
    assert.equal(out[0], 0x11 ^ 0x41);
    assert.equal(out[7], 0x11 ^ 0x48);
    assert.equal(out[8], 0x11 ^ 0x48);
    assert.equal(out[15], 0x11 ^ 0x41);
  });

  it('mangle liczy resztę z dzielenia tak jak bajt Javy', () => {
    assert.equal(mangle(Buffer.from('ff05', 'hex')).toString('hex'), 'fae2');
    assert.equal(mangle(Buffer.from([0x01, 0x02])).toString('hex'), '030c');
  });

  it('PKCS7 odróżnia złą długość od złego dopełnienia', () => {
    const key = Buffer.from('00112233445566778899aabbccddeeff', 'hex');
    const iv = Buffer.from('ffeeddccbbaa99887766554433221100', 'hex');
    const cipher = encrypt(key, iv, Buffer.from('abc'));
    assert.equal(cipher.length, 16);
    assert.equal(decrypt(key, iv, cipher).plain.toString(), 'abc');
    assert.equal(decrypt(key, iv, cipher.subarray(0, 15)).status, 'length');
  });
});

describe('ramki', () => {
  it('set_key trzyma klucz na offsecie 62', () => {
    const projectKey = Buffer.from('00112233445566778899aabbccddeeff', 'hex');
    const projectIv = Buffer.from('0102030405060708090a0b0c0d0e0f10', 'hex');
    const plain = buildSetKeyPlain({
      random32: Buffer.alloc(32, 0x44),
      projectIv,
      projectKey,
    });
    assert.equal(plain[32], 0x3a);
    assert.equal(plain[49], 0x3a);
    assert.equal(plain[50], 0x72);
    assert.deepEqual(parseSetKey(plain).projectKey, projectKey);
    assert.equal(identifyFrame(plain).type, 'req_set_key');
  });

  it('discovery ma wewnętrzne 32 B i IV w jawnym nagłówku', () => {
    const projectKey = Buffer.alloc(16, 0x22);
    const projectIv = Buffer.alloc(16, 0x33);
    const plain = buildDiscoveryRequest({
      projectKey,
      projectIv,
      rand: Buffer.alloc(30, 0x5a),
      omIp: '10.0.0.2',
    });
    assert.equal(plain[32], 0x3a);
    assert.equal(plain[49], 0x3a);
    assert.equal(plain.subarray(33, 49).equals(projectIv), true);
    assert.equal(identifyFrame(plain).type, 'req_discovery_clu');
  });

  it('req_start_ftp bez CRLF też jest typem ramki', () => {
    assert.equal(identifyFrame(Buffer.from('req_start_ftp')).type, 'req_start_ftp');
  });
});

describe('przebieg OM i urządzenia', () => {
  it('włącza nowe SN i po restarcie odpowiada PROJECT_KEY', async () => {
    const ctx = pair();
    const report = await runAcceptance(ctx.device, ctx.om);
    assert.equal(report.firstDiscovery, 'NONE');
    assert.equal(report.secondDiscovery, 'PROJECT_KEY');
    assert.equal(report.discoveryDelayMs, discoveryDelayMs(new Date(12345).getMilliseconds()));
    assert.equal(report.diagnostic, 'resp_diagnostic_refresh:000001b3:SUCCESS');
    assert.equal(report.reqNil, true);
    assert.equal(report.checkAlive, true);
    assert.equal(ctx.device.snapshot().ip, '10.1.0.20');
    assert.equal(ctx.device.snapshot().persisted, true);
    assert.equal(ctx.device.requests.at(-2), 'checkAlive()');
    assert.equal(ctx.journal.text().includes('BBBBBBBBBBBBBBBB'), false);
    assert.equal(ctx.journal.text().includes(ctx.projectKey.toString('hex')), false);
  });

  it('dziennik idzie na bieżąco do sink: czas, treść ramek, TFTP, bez klucza', async () => {
    const lines = [];
    let clock = 1000;
    const journal = createJournal({ now: () => (clock += 5), sink: (line) => lines.push(line) });
    const keys = factory();
    const device = createDevice({
      factory: keys,
      sn: 0x01020304,
      mac: Buffer.from('aabbccddeeff', 'hex'),
      secret: 'TestKey!',
      ip: '10.0.0.10',
      random: fillingRandom(),
      journal,
    });
    const projectKey = Buffer.from('BBBBBBBBBBBBBBBB', 'ascii');
    const om = createOm({
      factory: keys,
      projectKey,
      projectIv: Buffer.alloc(16, 1),
      secret: 'TestKey!',
      sn: 0x01020304,
      deviceIp: '10.1.0.20',
      gateway: '',
      peer: { address: '10.0.0.2', port: 41000 },
      random: fillingRandom(),
    });
    await runAcceptance(device, om);
    const text = lines.join('\n');
    assert.equal(lines.length, journal.entries().length);
    assert.match(lines[0], /^\d\d:\d\d:\d\d\.\d{3} \+0ms in 10\.0\.0\.2:41000 req_discovery_clu /);
    assert.equal(journal.entries()[1].dt, 5);
    assert.match(text, /req_set_key \[<32 B>:<IV 16 B>:req_set_key:<klucz 16 B>\\r\\n\] klucz session/);
    assert.match(text, /req_start_ftp \[req_start_ftp\\r\\n\] klucz project/);
    assert.match(text, /out 10\.0\.0\.2:41000 resp_reset \[resp_reset:10\.1\.0\.20\]/);
    assert.match(text, /tftp 10\.0\.0\.2:41000 WRQ a:\\USER\.LUA tryb octet opcje brak/);
    assert.match(text, /zapisany a:\\USER\.LUA 16 B, bloki 1 × 512 B, .*CRLF 0, samotne LF 1/);
    assert.match(text, /odczytany m:\\DIAGNOSTIC_PACK\.JSON \d+ B/);
    assert.match(text, /wysłany ERROR 1 File not found \(a:\\CLOUD-PUBLIC\.CRT\)/);
    assert.match(text, /req \[req:10\.0\.0\.2:00ab12:checkAlive\(\)\\r\\n\]/);
    assert.equal(text.includes('BBBBBBBBBBBBBBBB'), false);
    assert.equal(text.includes(projectKey.toString('hex')), false);
  });

  it('CLOUD-PUBLIC.CRT tylko z opcji, CSR nigdy', async () => {
    const crt = Buffer.from('-----BEGIN CERTIFICATE-----\r\nAAAA\r\n-----END CERTIFICATE-----\r\n');
    const keys = factory();
    const device = createDevice({
      factory: keys,
      sn: 0x01020304,
      mac: Buffer.from('aabbccddeeff', 'hex'),
      secret: 'TestKey!',
      ip: '10.0.0.10',
      random: fillingRandom(),
      cloudCrt: crt,
    });
    const om = createOm({
      factory: keys,
      projectKey: Buffer.from('BBBBBBBBBBBBBBBB', 'ascii'),
      projectIv: Buffer.alloc(16, 1),
      secret: 'TestKey!',
      sn: 0x01020304,
      deviceIp: '10.1.0.20',
      peer: { address: '10.0.0.2', port: 41000 },
      random: fillingRandom(),
    });
    const report = await runAcceptance(device, om, { cloudCrt: crt });
    assert.equal(report.cloudCrt, crt.length);
  });

  it('req: z adresem w postaci Javy i FirmwareVersion CLU', async () => {
    const ctx = pair();
    await runAcceptance(ctx.device, ctx.om);
    const ask = (body) => {
      const plain = `req:/10.0.0.2:0000f46b:${body}`;
      const replies = ctx.device.receiveUdp(seal(ctx.projectKey, ctx.om.projectIv, plain), ctx.om.peer);
      return replies.length ? decrypt(ctx.projectKey, ctx.om.projectIv, replies[0].payload).plain.toString('latin1') : null;
    };
    assert.equal(ask('checkAlive()'), 'resp:10.1.0.20:0000f46b:01020304');
    assert.equal(ask(`CLU${0x01020304}:get(17)`), 'resp:10.1.0.20:0000f46b:9.9.9');
  });

  it('clientRegister dostaje clientReport z zerem na każdą pozycję', () => {
    const { parseClientRegister } = require('../lib/device');
    const parsed = parseClientRegister('SYSTEM:clientRegister("10.0.0.2",4344,31640,{{DIN1459,1},"x,y",nil,{POW7,{1,2}}})');
    assert.deepEqual(parsed.items, ['{DIN1459,1}', '"x,y"', 'nil', '{POW7,{1,2}}']);
    assert.equal(parsed.id, 31640);
    assert.equal(parseClientRegister('SYSTEM:clientDestroy("10.0.0.2",4344,1)'), null);
    const { parseFetchValues } = require('../lib/device');
    assert.deepEqual(parseFetchValues('SYSTEM:fetchValues({{STO99999,1}})').items, ['{STO99999,1}']);
  });

  it('dziennik zapisuje także ramki odrzucone i nieodszyfrowane', () => {
    const lines = [];
    const ctx = pair();
    const device = createDevice({
      factory: factory(),
      sn: 0x01020304,
      mac: Buffer.from('aabbccddeeff', 'hex'),
      secret: 'TestKey!',
      journal: createJournal({ sink: (line) => lines.push(line) }),
    });
    device.receiveUdp(Buffer.alloc(32, 7), ctx.om.peer);
    device.receiveUdp(seal(factory().key, factory().iv, 'req_discovery_clu:zly\r\n'), ctx.om.peer);
    assert.match(lines[0], / in 10\.0\.0\.2:41000 \? nieodszyfrowane żadnym kluczem, 32 B$/);
    assert.match(lines[1], /req_discovery_clu \[req_discovery_clu:zly\\r\\n\] klucz factory, odrzucone/);
  });

  it('zły SN przy set_clu_ip nie zmienia adresu', async () => {
    const ctx = pair();
    const rand = Buffer.alloc(30, 0x5a);
    const plain = buildDiscoveryRequest({
      projectKey: ctx.projectKey,
      projectIv: ctx.om.projectIv,
      rand,
      omIp: '10.0.0.2',
    });
    const replies = ctx.device.receiveUdp(seal(ctx.om.factory.key, ctx.om.factory.iv, plain), ctx.om.peer);
    replies[0].commit();
    const wrong = seal(ctx.om.privateKey, replies[0] && ctx.om.privateKey, 'req_set_clu_ip:00000099:10.9.9.9\r\n');
    // Powyższe szyfruje złym IV. Właściwy IV jest w odpowiedzi discovery – bierzemy go z urządzenia
    // dopiero po odszyfrowaniu. Tu wystarczy ramka zaszyfrowana kluczem sesji.
    const opened = decrypt(ctx.om.factory.key, ctx.om.projectIv, replies[0].payload);
    const { parseDiscoveryResponse } = require('../lib/frames');
    const parsed = parseDiscoveryResponse(opened.plain);
    const ignored = ctx.device.receiveUdp(
      seal(ctx.om.privateKey, parsed.deviceIv, 'req_set_clu_ip:00000099:10.9.9.9\r\n'),
      ctx.om.peer,
    );
    assert.equal(ignored.length, 0);
    assert.equal(ctx.device.snapshot().ip, '10.0.0.10');
    assert.equal(wrong.length > 0, true);
  });

  it('przed set_key nie wykonuje req:', () => {
    const ctx = pair();
    const packet = seal(ctx.projectKey, ctx.om.projectIv, 'req:10.0.0.2:000001:1\r\n');
    assert.equal(ctx.device.receiveUdp(packet, ctx.om.peer).length, 0);
    assert.equal(ctx.device.snapshot().phase, 'factory');
  });
});

describe('TFTP', () => {
  it('netascii nie zamienia końców linii', async () => {
    const stored = new Map();
    const server = createTftpServer({
      active: () => true,
      read(volume, name) {
        const data = stored.get(`${volume}:${name}`);
        return data ? { data } : { error: 1, message: 'File not found' };
      },
      write(volume, name, data) {
        stored.set(`${volume}:${name}`, Buffer.from(data));
        return null;
      },
    });
    const exchange = (packet) => {
      const replies = server.onPacket(packet);
      return replies[0] || null;
    };
    const body = Buffer.from('linia\nlinia\n', 'ascii');
    await putFile(exchange, 'a:\\USER.LUA', body);
    const back = await getFile(exchange, 'a:\\USER.LUA');
    assert.deepEqual(back, body);
    const netascii = server.onPacket(rrqPacket('a:\\USER.LUA', 'netascii'));
    assert.equal(netascii[0].subarray(4).toString('ascii').includes('\r'), false);
  });
});

describe('projekt, sonda, wektory', () => {
  it('czyta keyBytes z zipa i nie bierze ich z diagnostics', () => {
    const key = Buffer.alloc(16, 0x42);
    const iv = Buffer.alloc(16, 0x24);
    const live = `<project><keyBytes>${key.toString('base64')}</keyBytes><ivBytes>${iv.toString('base64')}</ivBytes></project>`;
    const stale = '<project><keyBytes>AAAAAAAAAAAAAAAAAAAAAA==</keyBytes><ivBytes>BBBBBBBBBBBBBBBBBBBBBB==</ivBytes></project>';
    const zip = writeZip([
      { name: 'diagnostics/old/system.xml', data: stale },
      { name: 'system.xml', data: live },
    ]);
    const got = readProjectKeyFromBuffer(zip);
    assert.deepEqual(got.key, key);
    assert.deepEqual(got.iv, iv);
    assert.equal(readEntry(zip, 'system.xml').toString('utf8'), live);
  });

  it('probe nie składa discovery ani execute', () => {
    const list = probeExpressions({ localIp: '10.0.0.2', register: true, clu: 'CLU1' });
    assert.equal(list.some((item) => /^SYSTEM:clientDestroy\("[\d.]+",4344,1\)$/.test(item)), true);
    assert.throws(() => probeExpressions({ extra: ['DOU1:execute(0)'] }), /nie wysyła/);
    const packet = probePacket({
      projectKey: Buffer.alloc(16, 1),
      projectIv: Buffer.alloc(16, 2),
      localIp: '10.0.0.2',
      session: 1,
      expression: 'checkAlive()',
    });
    const opened = decrypt(Buffer.alloc(16, 1), Buffer.alloc(16, 2), packet);
    assert.match(opened.plain.toString('ascii'), /^req:10\.0\.0\.2:/);
    assert.equal(assertUnicastIpv4('10.0.0.2'), '10.0.0.2');
    assert.throws(() => assertUnicastIpv4('255.255.255.255'), /D-21/);
    assert.throws(() => assertUnicastIpv4('192.168.1.255'), /D-21/);
  });

  it('wektory są syntetyczne i dają się odszyfrować', () => {
    const vectors = buildVectors();
    const cipher = Buffer.from(vectors.pkcs7.cipher, 'hex');
    const plain = decrypt(
      Buffer.from(vectors.pkcs7.key, 'hex'),
      Buffer.from(vectors.pkcs7.iv, 'hex'),
      cipher,
    );
    assert.equal(plain.plain.toString('hex'), vectors.pkcs7.plain);
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'grenton-vectors-'));
    const file = writeVectors(dir);
    const text = fs.readFileSync(file, 'utf8');
    assert.match(text, /Klucze syntetyczne/);
    const secrets = path.join(__dirname, '..', '..', '..', 'src', 'app', 'grenton_secrets.h');
    if (fs.existsSync(secrets)) {
      const { readFactoryConstants } = require('../lib/secrets');
      const constants = readFactoryConstants(secrets);
      for (const value of Object.values(constants)) {
        assert.equal(text.includes(value.toString('hex')), false);
      }
    }
  });

  it('user.lua dorasta do żądanego rozmiaru', () => {
    const source = syntheticUserLua(1000);
    assert.ok(Buffer.byteLength(source) >= 1000);
    assert.match(source, /^function fn_0\(\)/);
  });
});

describe('XML', () => {
  it('pomija cechy w komentarzu', () => {
    const xml = `<?xml version="1.0"?>
      <CLU typeName="CLU_ZWAVE_2" firmwareType="00000003" firmwareVersion="00000203" hardwareType="00000013" hardwareVersion="00000001">
        <interface>
          <features>
            <feature index="0" name="Uptime" type="num" get="true" set="false"/>
            <!-- <feature index="15" name="Ukryta" type="num" get="true" set="true"/> -->
          </features>
          <methods>
            <method index="0" name="AddToLog" call="execute"/>
          </methods>
          <events>
            <event address="0" name="OnInit"/>
          </events>
        </interface>
        <objects><object name="Timer" maxInstances="64" version="1"/></objects>
        <options><option name="maxTfBusModules" value="48"/></options>
      </CLU>`;
    const model = parseInterfaceFile(xml, 'clu_test.xml');
    assert.deepEqual(model.features.map((feature) => feature.name), ['Uptime']);
    const header = renderHeader(model, '1.13.1');
    assert.match(header, /kSourceFile = "clu_test.xml"/);
    assert.equal(header.includes('Ukryta'), false);
    assert.match(header, /maxTfBusModules/);
  });

  it('CLU fv203 z OM ma 31 cech, 10 metod i 7 zdarzeń', () => {
    const file = path.join(OM_INTERFACES, 'clu_ZWAVE_2_ft00000003_fv203_ht00000013_hv00000001.xml');
    if (!fs.existsSync(file)) return;
    const model = parseInterfaceFile(fs.readFileSync(file, 'utf8'), path.basename(file));
    assert.equal(model.features.length, 31);
    assert.equal(model.methods.length, 10);
    assert.equal(model.events.length, 7);
    assert.equal(model.features.some((feature) => feature.index === 15), false);
    assert.equal(model.methods.some((method) => method.name === 'ClearNetwork'), false);
    assert.equal(model.virtualObjects.length, 12);
  });

  it('object_timer_v1 ma klasę 6, cztery cechy i OnTimer', () => {
    const file = path.join(OM_INTERFACES, 'object_timer_v1.xml');
    if (!fs.existsSync(file)) return;
    const model = parseInterfaceFile(fs.readFileSync(file, 'utf8'), path.basename(file));
    assert.equal(model.kind, 'object');
    assert.equal(model.classId, 6);
    assert.equal(model.name, 'Timer');
    assert.deepEqual(model.features.map((feature) => feature.name), ['Time', 'Mode', 'State', 'Value']);
    assert.equal(model.events[0].name, 'OnTimer');
    const header = renderHeader(model, '1.13.1');
    assert.match(header, /kClassId = 6/);
    assert.match(header, /OnPause/);
  });

  it('method set= attribute is read into set_value; absent set= gives -1', () => {
    const xml = `<?xml version="1.0"?>
      <module name="SMART_PANEL_FM_4" typeId="03">
        <firmware typeId="03" version="07">
          <object class="30" count="16" name="PANEL_BUTTON" type="in">
            <interface>
              <features/>
              <methods>
                <method index="0" name="ShowOK"      call="execute" set="0"/>
                <method index="0" name="ShowError"   call="execute" set="1"/>
                <method index="1" name="LedSwitchOn" call="execute" set="2"/>
                <method index="2" name="RedLedSwitchOn" call="execute" set="16"/>
                <method index="2" name="LedSwitchOff"   call="execute" set="4"/>
                <method index="3" name="SetLabel"    call="execute"/>
              </methods>
              <events/>
            </interface>
          </object>
        </firmware>
      </module>`;
    const model = parseInterfaceFile(xml, 'test_module.xml');
    assert.equal(model.kind, 'module');
    const methods = model.firmwares[0].objects[0].methods;
    assert.equal(methods[0].name, 'ShowOK');
    assert.equal(methods[0].set_value, 0);
    assert.equal(methods[1].set_value, 1);
    assert.equal(methods[2].set_value, 2);
    assert.equal(methods[3].set_value, 16);
    assert.equal(methods[4].set_value, 4);
    // method without set= attribute must give -1
    assert.equal(methods[5].name, 'SetLabel');
    assert.equal(methods[5].set_value, -1);
    // header must include all set_value fields in the C++ initialiser list
    const header = renderHeader(model, '1.13.1');
    assert.match(header, /"ShowOK", "execute", 0/);
    assert.match(header, /"ShowError", "execute", 1/);
    assert.match(header, /"RedLedSwitchOn", "execute", 16/);
    assert.match(header, /"SetLabel", "execute", -1/);
  });
});

describe('config.txt', () => {
  it('ma nagłówek CLU_ZWAVE_2 i linię IO_MODULE_DIN_8', () => {
    const text = configTxt({
      sn: 0x01020304,
      mac: Buffer.from('aabbccddeeff', 'hex'),
      modules: [{ sn: 0x01020305, hwType: 0x1e, fwType: 0x02, fwApiVer: 0x02 }],
    });
    assert.equal(text, [
      '00000000',
      '01020304',
      'aa:bb:cc:dd:ee:ff',
      '00000003',
      '00000203',
      '00000013',
      '00000001',
      '01020305:1e:02:02',
      '',
    ].join('\r\n'));
  });
});

describe('SMART_PANEL_FM_4 moduł', () => {
  it('MODULE_TYPES zawiera SMART_PANEL_FM_4 z poprawnymi identyfikatorami TF-Bus', () => {
    // hwType=0x03, fwType=0x03, fwApiVer=0x07 (test_grenton_devices.cpp:607 i module_SMART_PANEL_FM_4_fv07_03.h).
    assert.ok(MODULE_TYPES.SMART_PANEL_FM_4, 'brak wpisu SMART_PANEL_FM_4 w MODULE_TYPES');
    const sp = MODULE_TYPES.SMART_PANEL_FM_4;
    assert.equal(sp.hwType, 0x03);
    assert.equal(sp.fwType, 0x03);
    assert.equal(sp.fwApiVer, 0x07);
  });

  it('config.txt zawiera linię <SN>:03:03:07 dla SMART_PANEL_FM_4', () => {
    // moduleLine() formatuje hwType:fwType:fwApiVer jako hex (F-03); bit 7 jest zerowany.
    const text = configTxt({
      sn: 0x01020304,
      mac: Buffer.from('aabbccddeeff', 'hex'),
      modules: [{ sn: 0x00000100, hwType: 0x03, fwType: 0x03, fwApiVer: 0x07 }],
    });
    assert.ok(text.includes('00000100:03:03:07'), `brak linii modułu, config.txt: ${text}`);
  });

  it('createDevice przyjmuje --module SMART_PANEL_FM_4 bez błędu', () => {
    // Weryfikuje, że buildModules() nie rzuca "nieznany typ modułu" dla SMART_PANEL_FM_4.
    assert.doesNotThrow(() => createDevice({
      factory: { key: Buffer.alloc(16, 0x41), mix: Buffer.alloc(16, 0x42) },
      sn: 0x10000099,
      mac: Buffer.from([0x02, 0x00, 0x00, 0x00, 0x00, 0x99]),
      secret: 'AAAAAAAA',
      modules: [{ type: 'SMART_PANEL_FM_4' }],
    }));
  });
});

describe('UDP', () => {
  it('odpowiada na discovery wysłane na 127.0.0.1', async () => {
    const ctx = pair(10000);
    const server = dgram.createSocket('udp4');
    const client = dgram.createSocket('udp4');
    await new Promise((resolve, reject) => {
      server.once('error', reject);
      server.bind(0, '127.0.0.1', resolve);
    });
    server.on('message', (payload, rinfo) => {
      for (const reply of ctx.device.receiveUdp(payload, rinfo)) {
        setTimeout(() => {
          reply.commit?.();
          server.send(reply.payload, rinfo.port, rinfo.address);
        }, reply.delayMs);
      }
    });
    const plain = buildDiscoveryRequest({
      projectKey: ctx.projectKey,
      projectIv: ctx.om.projectIv,
      rand: Buffer.alloc(30, 0x11),
      omIp: '127.0.0.1',
    });
    const packet = seal(ctx.om.factory.key, ctx.om.factory.iv, plain);
    const response = new Promise((resolve) => {
      const timer = setTimeout(() => resolve(null), 2000);
      client.once('message', (payload) => {
        clearTimeout(timer);
        resolve(payload);
      });
    });
    const port = server.address().port;
    await new Promise((resolve, reject) => {
      client.send(packet, port, '127.0.0.1', (error) => (error ? reject(error) : resolve()));
    });
    const got = await response;
    assert.ok(got, 'brak odpowiedzi UDP');
    const opened = decrypt(ctx.om.factory.key, ctx.om.projectIv, got);
    assert.equal(opened.status, 'ok');
    server.close();
    client.close();
  });
});

describe('klasyfikacja proof', () => {
  it('rozpoznaje PROJECT_KEY i GRENTON_KEY', () => {
    const keys = factory();
    const secret = mix(keys.mix, Buffer.from('TestKey!', 'ascii'));
    const rand = Buffer.alloc(30, 0x5a);
    const deviceIv = Buffer.alloc(16, 0x7);
    const project = encrypt(secret, deviceIv, mangle(rand));
    assert.equal(classifyProof({
      proof: project, deviceIv, rand, privateKey: secret, factoryKey: keys.key,
    }), 'PROJECT_KEY');
    const grenton = encrypt(keys.key, deviceIv, mangle(mangle(rand)));
    assert.equal(classifyProof({
      proof: grenton, deviceIv, rand, privateKey: secret, factoryKey: keys.key,
    }), 'GRENTON_KEY');
    assert.equal(classifyProof({
      proof: Buffer.alloc(32, 1), deviceIv, rand, privateKey: secret, factoryKey: keys.key,
    }), 'NONE');
  });
});

describe('Plan step 4.2 modules', () => {
  it('config.txt puts 1-Wire sensors after TF-Bus modules with ff:28:03', () => {
    const text = configTxt({
      sn: 0x0d1cef01,
      mac: Buffer.from('049162d75da9', 'hex'),
      modules: [
        { ...MODULE_TYPES.ANALOG_DIN, sn: 0x05f5e105 },
        { ...MODULE_TYPES.ONE_WIRE, sn: 0x035f8451 },
        { ...MODULE_TYPES.DIGITAL_INPUT_MINI_FM, sn: 0x05f5e106 },
      ],
    });
    assert.ok(text.endsWith('05f5e105:19:02:01\r\n05f5e106:37:02:01\r\n035f8451:ff:28:03\r\n'), text);
  });

  it('CONFIG.JSON lists only TF-Bus devices', () => {
    const object = configObject({
      sn: 1,
      mac: Buffer.alloc(6),
      modules: [{ ...MODULE_TYPES.DIGITAL_INPUT_MINI_FM, sn: 5 }, { ...MODULE_TYPES.ONE_WIRE, sn: 0xb2317c2a }],
    });
    assert.equal(object.tfbusDevices.length, 1);
    assert.equal(object.tfbusDevices[0].hwType, 0x37);
  });
});

