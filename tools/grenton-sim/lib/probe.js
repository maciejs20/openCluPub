'use strict';

// Sonda produkcyjna: wyłącznie odczyty i rejestracje, które sama usuwa (D-21, P-10).
// Discovery, set, execute i reset nie mają tu ścieżki – nawet gdy ktoś poda je w --expr.

const { PROBE_READS, CLIENT_REPORT_PORT } = require('./constants');
const { buildReq, seal } = require('./frames');

const FORBIDDEN = /execute|req_discovery|set_key|req_reset|req_set_clu_ip|\bset\s*\(/i;

function assertReadable(expression) {
  if (FORBIDDEN.test(expression)) {
    throw new Error(`probe nie wysyła wyrażeń zmieniających stan: ${expression}`);
  }
}

/**
 * Lista wyrażeń. Bez `extra` dokłada odczyty P-10 (bez nazw obiektów) oraz, gdy podano, get(0).
 * @param {{localIp?: string, dout?: string, clu?: string, register?: boolean, extra?: string[]}} options
 */
function probeExpressions(options = {}) {
  const list = options.extra ? [...options.extra] : [...PROBE_READS];
  if (!options.extra && options.dout) list.push(`${options.dout}:get(0)`);
  if (!options.extra && options.clu) list.push(`${options.clu}:get(0)`);
  if (options.register) {
    if (!options.localIp) throw new Error('rejestracja klienta wymaga adresu lokalnego');
    const name = options.clu || 'CLUx';
    list.push(`SYSTEM:clientRegister("${options.localIp}",${CLIENT_REPORT_PORT},1,{{${name},0}})`);
    // Sygnatura jak w OM (OMLCommand.buildDestroyCommand): adres, port i id klienta z rejestracji.
    list.push(`SYSTEM:clientDestroy("${options.localIp}",${CLIENT_REPORT_PORT},1)`);
  }
  for (const expression of list) assertReadable(expression);
  return list;
}

function probePacket({ projectKey, projectIv, localIp, session, expression }) {
  assertReadable(expression);
  return seal(projectKey, projectIv, buildReq(localIp, session, expression));
}

module.exports = { assertReadable, probeExpressions, probePacket };
