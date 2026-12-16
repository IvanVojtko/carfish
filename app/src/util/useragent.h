#pragma once

#include <QString>

// What Carfish calls itself to map servers. OpenStreetMap's tile and search
// servers refuse clients that don't identify themselves.
inline QString carfishUserAgent()
{
    return QStringLiteral("Carfish/0.4 (SailfishOS Android Auto; personal use)");
}
