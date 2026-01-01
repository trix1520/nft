# Maintainer: NFT Bot <nft@example.com>
pkgname=nft-telegram-bot
pkgver=1.0.0
pkgrel=1
pkgdesc="Telegram bot for collecting NFT gifts"
arch=('x86_64')
url="https://github.com/yourusername/nft-telegram-bot"
license=('MIT')
depends=('curl' 'openssl' 'jansson' 'sqlite')
makedepends=('gcc' 'make')
source=("$pkgname-$pkgver.tar.gz")
sha256sums=('SKIP')

build() {
  cd "$srcdir/$pkgname-$pkgver"
  make
}

package() {
  cd "$srcdir/$pkgname-$pkgver"
  make DESTDIR="$pkgdir" install
}
