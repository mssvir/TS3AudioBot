// Licensed under the Open Software License v. 3.0.
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Hosting.Server;
using Microsoft.AspNetCore.Hosting.Server.Features;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Http.Features;
using Microsoft.Extensions.DependencyInjection;
using NUnit.Framework;
using System;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using TS3AudioBot.Web;

namespace TS3ABotUnitTests
{
	[TestFixture]
	public sealed class WebListenerTests
	{
		[Test]
		public async Task ActualExplicitLoopbackKestrelReportsConfiguredBodyLimit()
		{
			using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
			// Port zero is supported for explicit IP binding, not ListenLocalhost.
			// Never bind wildcard or a production port in this fixture.
			using var host = WebServer.CreateListenerBuilder(new[] { "http://127.0.0.1" }, 0)
				.Configure(app => app.Run(ctx =>
				{
					var limit = ctx.Features.Get<IHttpMaxRequestBodySizeFeature>();
					return ctx.Response.WriteAsync(limit?.MaxRequestBodySize?.ToString() ?? "missing");
				})).Build();
			try
			{
				await host.StartAsync(timeout.Token);
				var addresses = host.Services.GetRequiredService<IServer>().Features.Get<IServerAddressesFeature>();
				Assert.IsNotNull(addresses);
				var uri = new Uri(addresses.Addresses.Single());
				Assert.AreEqual("127.0.0.1", uri.Host);
				Assert.Greater(uri.Port, 0);
				using var client = new HttpClient(new HttpClientHandler { UseProxy = false });
				using var response = await client.GetAsync(uri, timeout.Token);
				Assert.AreEqual(HttpStatusCode.OK, response.StatusCode);
				Assert.AreEqual("3000000", await response.Content.ReadAsStringAsync());
			}
			finally
			{
				using var stop = new CancellationTokenSource(TimeSpan.FromSeconds(5));
				await host.StopAsync(stop.Token);
			}
		}

		[TestCase("*", "http://127.0.0.1")]
		[TestCase("localhost", null)]
		public void SpecialBindingDoesNotSetExplicitUrls(string special, string other)
		{
			// Build only; neither branch opens a listener. The wildcard
			// precedence is preserved without exposing a network interface.
			var hosts = other == null ? new[] { special } : new[] { special, other };
			var builder = WebServer.CreateListenerBuilder(hosts, 0);
			Assert.IsTrue(string.IsNullOrEmpty(builder.GetSetting(WebHostDefaults.ServerUrlsKey)));
		}
	}
}
