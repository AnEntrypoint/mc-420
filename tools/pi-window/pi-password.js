const fs = require('fs');
module.exports = function readPiPassword() {
  const file = process.env.ALOOP_PI_PASSWORD_FILE || '/config/.secrets/aloop-pi.pass';
  if ((fs.statSync(file).mode & 0o777) !== 0o600) throw new Error(file + ' must be mode 600');
  return fs.readFileSync(file, 'utf8').trim();
};
