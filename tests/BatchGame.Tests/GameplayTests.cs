using BatchGame.Engine.Client;
using BatchGame.Engine.Input;
using BatchGame.Engine.Ledger;
using BatchGame.Engine.Net;
using BatchGame.Shooter;

namespace BatchGame.Tests;

public class GameplayTests
{
    [Fact]
    public void Clients_connect_and_get_distinct_player_ids()
    {
        var session = new Session(clients: 3);
        session.Run(200);

        Assert.All(session.Clients, c => Assert.Equal(ConnectionState.Connected, c.Client.State));
        Assert.Equal([0, 1, 2], session.Clients.Select(c => c.Client.PlayerId).Order());
        Assert.Equal(3, session.Server.Server.PlayerCount);
        Assert.All(session.Clients, c => Assert.Equal(3, c.Game.Latest!.PlayerCount));
    }

    [Fact]
    public void Server_moves_the_player_from_commands_alone()
    {
        var session = new Session(clients: 1);
        session.Run(200);
        var client = session.Clients[0];
        int id = client.Client.PlayerId;
        float startX = session.Sim.Players[id].Position.X;

        // Head toward the far side so the wall never stops us.
        var key = startX < ShooterRules.WorldWidth / 2f ? Key.D : Key.A;
        client.Input.Press(key);
        session.Run(500);
        client.Input.Release(key);
        session.Run(300);

        float moved = MathF.Abs(session.Sim.Players[id].Position.X - startX);
        Assert.InRange(moved, ShooterRules.PlayerSpeed * 0.5f - 15, ShooterRules.PlayerSpeed * 0.5f + 15);
    }

    [Fact]
    public void Prediction_moves_immediately_and_converges_on_the_server_position()
    {
        var session = new Session(clients: 1, latencyMs: 60);
        session.Run(500);
        var client = session.Clients[0];
        int id = client.Client.PlayerId;
        Assert.True(client.Game.HasPrediction);

        var before = client.Game.PredictedPosition;
        var serverBefore = client.Game.Latest!.Players[0].Position;
        var key = before.X < ShooterRules.WorldWidth / 2f ? Key.D : Key.A;

        client.Input.Press(key);
        session.Run(40); // less than one-way latency: the server cannot know yet

        Assert.NotEqual(before, client.Game.PredictedPosition);              // the local player already moved
        Assert.Equal(serverBefore, client.Game.Latest!.Players[0].Position); // the authoritative view did not

        session.Run(400);
        client.Input.Release(key);
        session.Run(600);

        // After acks catch up, prediction = server state, bit for bit (same code, snapped positions).
        Assert.Equal(session.Sim.Players[id].Position, client.Game.PredictedPosition);
    }

    [Fact]
    public void Shooting_a_player_kills_them_and_scores()
    {
        var session = new Session(clients: 2);
        session.Run(200);
        var (shooter, target) = (session.Clients[0], session.Clients[1]);
        int shooterId = shooter.Client.PlayerId, targetId = target.Client.PlayerId;

        AimAndFire(session, shooter, targetId);
        session.Run(3000);

        Assert.True(session.Sim.Players[shooterId].Score >= 1);
        Assert.True(session.Sim.Players[targetId].Deaths >= 1);
    }

    [Fact]
    public void Server_journal_replays_to_an_identical_state()
    {
        var journal = new MemoryStream();
        var session = new Session(clients: 3, latencyMs: 30, serverJournal: journal);
        session.Run(300);
        AimAndFire(session, session.Clients[0], session.Clients[1].Client.PlayerId);
        session.Clients[2].Input.Press(Key.W);
        session.Clients[2].Input.Press(Key.MouseLeft);
        session.Run(4000);

        var live = session.Sim;
        Assert.True(live.Players[session.Clients[0].Client.PlayerId].Score >= 1); // something actually happened
        byte[] recording = journal.ToArray();

        // A fresh server, fed only the journal, its output discarded.
        var replay = new TestServer(new ReplayEventSource(new MemoryStream(recording)), NullPacketSender.Instance);
        while (replay.Step()) { }

        Assert.Equal(live.CurrentTick, replay.Simulation.CurrentTick);
        Assert.Equal(live.ComputeStateHash(), replay.Simulation.ComputeStateHash());
    }

    [Fact]
    public void Server_sanitizes_commands_a_client_could_not_legitimately_send()
    {
        var sim = new BatchGame.Shooter.Simulation.ShooterSimulation();
        var clean = sim.Sanitize(new ShooterCommand { MoveX = sbyte.MinValue, AimX = -500, AimY = short.MaxValue, Buttons = (ShooterButtons)0xFF });

        Assert.Equal(-127, clean.MoveX);
        Assert.Equal(0, clean.AimX);
        Assert.Equal(ShooterRules.WorldHeight, clean.AimY);
        Assert.Equal(ShooterButtons.Fire, clean.Buttons);
    }

    private static void AimAndFire(Session session, TestClient shooter, int targetId)
    {
        shooter.Input.Press(Key.MouseLeft);
        shooter.Input.EveryFrame = (frame, now) =>
        {
            // The test "looks at the screen": aim at wherever the target currently is.
            var p = session.Sim.Players[targetId].Position;
            frame.PushPointer(now, (int)p.X, (int)p.Y);
        };
    }
}
