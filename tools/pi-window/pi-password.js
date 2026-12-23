const fs = require('fs');

const SHIPPED_PASSWORD = 'mc420';

function readPiPassword() {
  const file = process.env.ALOOP_PI_PASSWORD_FILE || '/config/.secrets/aloop-pi.pass';
  if ((fs.statSync(file).mode & 0o777) !== 0o600) throw new Error(file + ' must be mode 600');
  return fs.readFileSync(file, 'utf8').trim();
}

function rootLogin(username = 'root') {
  const passwords = [...new Set([readPiPassword(), SHIPPED_PASSWORD])];
  return { username, authHandler: passwords.map((password) => ({ type: 'password', username, password })) };
}

module.exports = readPiPassword;
module.exports.rootLogin = rootLogin;
