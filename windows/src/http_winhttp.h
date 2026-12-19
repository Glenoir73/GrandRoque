// SPDX-License-Identifier: GPL-3.0-or-later
// http_winhttp.h — Transport HTTP de l'application Windows, sur WinHTTP.
//
// WinHTTP fait partie de Windows : pas de bibliotheque a installer, pas de certificats a
// embarquer, et les reglages de proxy du systeme sont respectes — ce qui compte en entreprise.
// C'est la raison de ne pas avoir pris libcurl, qui aurait impose une dependance externe au
// projet alors qu'il n'en a aucune ailleurs.
#pragma once
#include "../../core/net/online.h"
#include <string>

class TransportWinHttp : public online::Transport {
public:
    TransportWinHttp();
    ~TransportWinHttp() override;

    online::Reponse poster(const std::string& url, const std::string& parametres) override;

private:
    void* m_session = nullptr;   // HINTERNET, garde opaque pour ne pas imposer windows.h ici
};
