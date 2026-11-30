#!/usr/bin/perl
# The OpenModelica runtime: paperboat-runtime/0 session mode in front of omc's own interactive server.
#
#   perl serve.pl <socket> [--native]   (the mode is always session; exec runs omc directly)
#
# omc listens on ZeroMQ over TCP only, which a --network=none container cannot offer the host. So this
# starts `omc --interactive=zmq` on the container's loopback and speaks to it as a ZeroMQ REQ peer (ZMTP 3,
# the NULL mechanism: a few lines, so the image needs no ZeroMQ binding), and serves the lease's Unix
# socket the way every runtime does. `eval` takes one omc expression and answers omc's reply as
# text/plain. omc answers one call at a time; requests from every connection run in arrival order.
# Perl, because the upstream omc image has it and no Python; core modules only.
# Text: JSON::PP->utf8 gives the requests as characters and encodes the replies' characters, while omc speaks
# UTF-8 bytes, so an expression is encoded on its way to omc and omc's reply decoded on its way back (#86).
use strict;
use warnings;
use IO::Socket::INET;
use Socket qw(IPPROTO_TCP TCP_NODELAY);
use IO::Socket::UNIX;
use IO::Select;
use JSON::PP;
use Encode ();
use POSIX ();

my $path = shift @ARGV or die "usage: serve.pl <socket> [--native]\n";
my $native = grep { $_ eq '--native' } @ARGV;
my $json = JSON::PP->new->utf8->canonical;
$| = 1;

# Natively, omc's ZeroMQ server is on the host's loopback with no authentication: any user of this computer could
# connect and run system(...) as you (pb#184). In a container it is the container's own (--network=none). So natively
# it runs only where no one else uses the computer: an account of a person's (/etc/passwd or a directory, with a login
# shell) or another user's processes running.
sub other_users {
  return grep { length } split /[\s,]+/, $ENV{PAPERBOAT_OTHER_USERS} if defined $ENV{PAPERBOAT_OTHER_USERS};   # the tests' stand-in
  my $first = $^O eq 'darwin' ? 501 : 1000;   # a person's first uid; up to 60000 (nobody, subordinate and dynamic uids above)
  my $person = sub { my $u = shift; $u >= $first && $u < 60000 && $u != $< };
  my %who;
  while (my @pw = getpwent()) { $who{$pw[0]} = 1 if $person->($pw[2]) && ($pw[8] // '') !~ m{/(nologin|false)\z} }
  endpwent();
  if (opendir my $d, '/proc') {
    for (grep /^\d+\z/, readdir $d) { my $uid = (stat "/proc/$_")[4]; $who{scalar(getpwuid $uid) // $uid} = 1 if defined $uid && $person->($uid) }
  }
  return sort keys %who;
}
if ($native and my @others = other_users()) {
  die "omc can't run natively here: its server listens on 127.0.0.1 with no password, and other users of this computer ("
    . join(', ', @others) . ") could run commands as you through it. Run it in a container: with podman installed, that is the default backend\n";
}

# ── omc ──
my $port = do { my $s = IO::Socket::INET->new(LocalAddr => '127.0.0.1', LocalPort => 0, Listen => 1) or die "no free port: $!\n"; my $p = $s->sockport; close $s; $p };
my $omc_pid = fork() // die "fork: $!\n";
if (!$omc_pid) {
  open STDIN, '<', '/dev/null';
  open STDOUT, '>&', \*STDERR;
  exec($ENV{PAPERBOAT_OMC} // 'omc', '--interactive=zmq', "--interactivePort=$port", '-z=paperboat') or POSIX::_exit(127);
}
$SIG{TERM} = $SIG{INT} = sub { kill 'KILL', $omc_pid; POSIX::_exit(130) };   # an interrupt ends the session: omc can't stop a call
END { kill 'KILL', $omc_pid if $omc_pid }

my $z;   # the ZMTP connection to omc
for (1 .. 600) {   # up to 60 s: omc reads its settings before it binds
  $z = IO::Socket::INET->new(PeerAddr => '127.0.0.1', PeerPort => $port) and last;
  die "omc exited at start\n" if waitpid($omc_pid, POSIX::WNOHANG()) == $omc_pid;
  select(undef, undef, undef, 0.1);
}
die "omc did not listen on $port\n" unless $z;
binmode $z;
setsockopt($z, IPPROTO_TCP, TCP_NODELAY, 1);   # a request is two frames: never wait for an ACK between them

sub zread { my $n = shift; my $buf = ''; while (length $buf < $n) { my $r = sysread($z, $buf, $n - length $buf, length $buf); die "omc went away\n" unless $r } $buf }
sub zframe {   # (flags, body)
  my ($f) = unpack 'C', zread(1);
  my $n = $f & 2 ? unpack('Q>', zread(8)) : unpack('C', zread(1));
  return ($f, $n ? zread($n) : '');
}
sub zframe_out { my ($flags, $body) = @_; my $n = length $body; $n > 255 ? pack('CQ>', $flags | 2, $n) . $body : pack('CC', $flags, $n) . $body }
sub zsend { syswrite $z, join '', map { zframe_out(@$_) } @_ }

# greeting: signature, version 3.0, NULL, client; then READY with our socket type
syswrite $z, "\xFF" . ("\0" x 8) . "\x7F" . "\x03\x00" . pack('a20', 'NULL') . "\0" . ("\0" x 31);
zread(64);
zsend([4, "\x05READY" . "\x0BSocket-Type" . pack('N', 3) . 'REQ']);
my ($f) = zframe();
die "omc did not say READY\n" unless $f & 4;

sub omc {   # one expression (characters), omc's reply (characters) with its trailing newline cut
  my $expr = Encode::encode('UTF-8', shift);
  zsend([1, ''], [0, $expr]);   # REQ's empty delimiter, then the expression, in one write
  my $out = '';
  for (;;) {
    my ($fl, $body) = zframe();
    next if $fl & 4;
    $out .= $body;
    last unless $fl & 1;
  }
  $out =~ s/[\r\n]+\z//;
  return readonly_hint(Encode::decode('UTF-8', $out));   # bytes that aren't UTF-8 (a Latin-1 file's comment) become U+FFFD
}

# A write into a read-only project ($PAPERBOAT_READONLY, an example: pb#85) says so and what to do, as the Julia and
# Python runtimes do (pb#90). omc says "Error writing to file <path>.", a model's own code "<path>: Permission
# denied" (Landlock) or "Read-only file system" (`:ro`); each such line naming the project gets the words, inside
# its string literal, before its closing quote.
sub readonly_hint {
  my $out = shift;
  my $project = $ENV{PAPERBOAT_PROJECT} // '';
  return $out unless $ENV{PAPERBOAT_READONLY} && $project ne '';
  $project =~ s{/+\z}{};
  my $hint = " (the project $project is read-only: it is an example; copy it to change it, or write under the working directory, "
           . POSIX::getcwd() . ')';
  my $denied = qr/Error writing to file|Permission denied|Read-only file system/;
  $out =~ s{^(.*?)("?[,;]?)$}{ my ($line, $end) = ($1, $2); $line =~ m{\Q$project\E(?=[/\s"':]|$)} && $line =~ $denied ? "$line$hint$end" : "$line$end" }mge;
  return $out;
}

my $version = omc('getVersion()');
$version =~ s/^"|"$//g;

# ── paperboat-runtime/0 ──
unlink $path;
my $listen = IO::Socket::UNIX->new(Local => $path, Listen => 16) or die "cannot listen on $path: $!\n";
my $sel = IO::Select->new($listen);
my %buf;

sub send_frame { my ($c, $msg) = @_; my $b = $json->encode($msg); syswrite $c, pack('V', length $b) . $b }
sub hello {
  send_frame(shift, {type => 'hello', protocol => 'paperboat-runtime/0', mode => 'session', pid => $$ + 0,
                     runtime => {name => 'omc', version => $version}, transports => ['uds'], ops => [qw(ping eval interrupt shutdown)]});
}

sub handle {
  my ($c, $req) = @_;
  my ($id, $op, $args) = ($req->{id}, $req->{op} // '', $req->{args} // {});
  my $reply = {id => $id, ok => JSON::PP::true};
  if ($op eq 'ping') { $reply->{result} = {} }
  elsif ($op eq 'eval') { $reply->{result} = {data => {'text/plain' => omc($args->{code} // '')}} }
  elsif ($op eq 'interrupt') { $reply->{result} = {interrupted => JSON::PP::false} }   # the daemon's interrupt ends the session
  elsif ($op eq 'shutdown') { send_frame($c, {%$reply, result => {}}); exit 0 }
  else { $reply = {id => $id, ok => JSON::PP::false, error => {type => 'UnknownOp', message => "no op $op"}} }
  send_frame($c, $reply);
}

for (;;) {
  for my $c ($sel->can_read) {
    if ($c == $listen) { my $n = $listen->accept or next; $sel->add($n); $buf{$n} = ''; hello($n); next }
    my $r = sysread($c, $buf{$c}, 65536, length $buf{$c});
    if (!$r) { $sel->remove($c); delete $buf{$c}; close $c; next }
    while (length $buf{$c} >= 4) {
      my $n = unpack 'V', $buf{$c};
      last if length $buf{$c} < 4 + $n;
      my $body = substr $buf{$c}, 4, $n;
      substr($buf{$c}, 0, 4 + $n) = '';
      my $req = eval { $json->decode($body) } or next;
      eval { handle($c, $req); 1 } or do {
        my $err = $@ =~ s/\s+\z//r;
        send_frame($c, {id => $req->{id}, ok => JSON::PP::false, error => {type => 'OmcError', message => $err}});
        exit 1 if $err eq 'omc went away';   # the lease ends; the client starts a new session
      };
    }
  }
}
