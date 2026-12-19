// SPDX-License-Identifier: GPL-3.0-or-later
// http_sockets.h — Transport HTTP minimal sur sockets POSIX, RESERVE AUX TESTS.
//
// Il sert a faire tourner le client en ligne contre un vrai api.php sur la machine de
// developpement, sans Windows ni WinHTTP. Il ne gere ni HTTPS, ni redirections, ni keep-alive :
// c'est volontairement le strict necessaire pour parler a `php -S 127.0.0.1:port`.
//
// Il partage en revanche la LECTURE de la reponse avec les vrais transports
// (core/net/http_reponse.h), Content-Length et decoupage en blocs compris. Ce n'etait pas le
// cas, et c'est une lecon : ce transport reproduisait le defaut du transport du bot, si bien
// que le banc d'essai ne pouvait pas le reveler.
//
// NE PAS L'UTILISER EN PRODUCTION. Le vrai transport de l'application Windows est
// windows/src/http_winhttp.cpp, qui parle HTTPS et respecte les reglages de proxy du systeme.
#pragma once
#include "../net/online.h"
#include "../net/http_reponse.h"
#include <string>

namespace test {

class TransportSockets : public online::Transport {
public:
    online::Reponse poster(const std::string& url, const std::string& parametres) override;
};

} // namespace test
